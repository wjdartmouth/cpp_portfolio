#include "httpget/client.hpp"

#include "httpget/text.hpp"

#include <algorithm>
#include <cstdint>
#include <curl/curl.h>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

namespace httpget {
namespace {

struct Job {
    Request request;
    Response response;
    int attempt = 0;
    bool done = false;
    bool in_flight = false;
    bool oversized = false;
    bool keep_body = true;
    std::size_t max_bytes = 0;
    std::chrono::steady_clock::time_point ready_at{};
    std::chrono::steady_clock::time_point started{};
};

struct InFlight {
    CURLM* multi = nullptr;
    CURL* easy = nullptr;
    curl_slist* headers = nullptr;
    bool added = false;
    char error_buffer[CURL_ERROR_SIZE] = {};

    InFlight() = default;
    InFlight(const InFlight&) = delete;
    InFlight& operator=(const InFlight&) = delete;

    ~InFlight() {
        if (added && multi != nullptr && easy != nullptr) {
            curl_multi_remove_handle(multi, easy);
        }
        if (headers != nullptr) {
            curl_slist_free_all(headers);
        }
        if (easy != nullptr) {
            curl_easy_cleanup(easy);
        }
    }
};

class Multi {
public:
    Multi() {
        multi_ = curl_multi_init();
        if (multi_ == nullptr) {
            throw std::runtime_error("curl_multi_init failed");
        }
    }

    Multi(const Multi&) = delete;
    Multi& operator=(const Multi&) = delete;

    ~Multi() {
        if (multi_ != nullptr) {
            curl_multi_cleanup(multi_);
        }
    }

    [[nodiscard]] CURLM* get() const { return multi_; }

private:
    CURLM* multi_ = nullptr;
};

struct CurlGlobal {
    CurlGlobal() {
        const CURLcode code = curl_global_init(CURL_GLOBAL_DEFAULT);
        if (code != CURLE_OK) {
            throw std::runtime_error(std::string("curl_global_init: ") + curl_easy_strerror(code));
        }
    }

    ~CurlGlobal() { curl_global_cleanup(); }
};

void ensure_curl() {
    static const CurlGlobal global;
}

void require_easy(CURLcode code) {
    if (code != CURLE_OK) {
        throw std::runtime_error(std::string("curl_easy_setopt: ") + curl_easy_strerror(code));
    }
}

void require_multi(CURLMcode code) {
    if (code != CURLM_OK) {
        throw std::runtime_error(std::string("curl multi: ") + curl_multi_strerror(code));
    }
}

extern "C" std::size_t write_callback(char* ptr, std::size_t size, std::size_t nmemb,
                                      void* userdata) {
    auto* job = static_cast<Job*>(userdata);
    if (size != 0 && nmemb > std::numeric_limits<std::size_t>::max() / size) {
        job->oversized = true;
        return 0;
    }
    const std::size_t bytes = size * nmemb;
    if (bytes == 0) {
        return 0;
    }
    if (job->response.bytes > job->max_bytes || bytes > job->max_bytes - job->response.bytes) {
        job->oversized = true;
        return 0;
    }
    try {
        job->response.bytes += bytes;
        if (job->keep_body) {
            job->response.body.append(ptr, bytes);
        }
    } catch (const std::bad_alloc&) {
        job->oversized = true;
        return 0;
    }
    return bytes;
}

extern "C" std::size_t header_callback(char* ptr, std::size_t size, std::size_t nmemb,
                                       void* userdata) {
    auto* job = static_cast<Job*>(userdata);
    if (size != 0 && nmemb > std::numeric_limits<std::size_t>::max() / size) {
        return 0;
    }
    const std::size_t bytes = size * nmemb;
    std::string_view line(ptr, bytes);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
        line.remove_suffix(1);
    }
    if (line.empty()) {
        return bytes;
    }
    if (line.starts_with("HTTP/")) {
        job->response.headers.clear();
        return bytes;
    }
    const auto colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        return bytes;
    }
    const auto name = trim(line.substr(0, colon));
    const auto value = trim(line.substr(colon + 1));
    if (!name.empty()) {
        try {
            job->response.headers.push_back(Header{std::string(name), std::string(value)});
        } catch (const std::bad_alloc&) {
            return 0;
        }
    }
    return bytes;
}

bool allowed_url(std::string_view url, std::string& error) {
    if (url.empty()) {
        error = "URL is empty";
        return false;
    }
    if (url.size() > 8192) {
        error = "URL is too long";
        return false;
    }
    if (url.find_first_of(" \t\r\n") != std::string_view::npos) {
        error = "URL contains whitespace";
        return false;
    }
    const auto scheme_end = url.find("://");
    if (scheme_end == std::string_view::npos || scheme_end == 0) {
        error = "only http and https URLs are supported";
        return false;
    }
    const auto scheme = upper_copy(url.substr(0, scheme_end));
    if (scheme != "HTTP" && scheme != "HTTPS") {
        error = "only http and https URLs are supported";
        return false;
    }
    return true;
}

std::chrono::milliseconds jitter(std::mt19937& rng, std::chrono::milliseconds delay) {
    if (delay.count() <= 1) {
        return delay;
    }
    std::uniform_int_distribution<std::int64_t> dist(delay.count() / 2, delay.count());
    return std::chrono::milliseconds(dist(rng));
}

void mark_done(Job& job) {
    job.done = true;
    job.in_flight = false;
    if (job.started.time_since_epoch().count() != 0) {
        job.response.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - job.started);
    }
    if (job.response.final_url.empty()) {
        job.response.final_url = job.response.url;
    }
}

std::unique_ptr<InFlight> start_attempt(Multi& multi, Job& job, const ClientOptions& options) {
    ++job.attempt;
    job.response.attempts = job.attempt;
    job.response.body.clear();
    job.response.bytes = 0;
    job.response.headers.clear();
    job.response.status = 0;
    job.response.error.clear();
    job.response.final_url.clear();
    job.oversized = false;
    if (job.attempt == 1) {
        job.started = std::chrono::steady_clock::now();
    }

    auto flight = std::make_unique<InFlight>();
    flight->multi = multi.get();
    flight->easy = curl_easy_init();
    if (flight->easy == nullptr) {
        throw std::runtime_error("curl_easy_init failed");
    }

    for (const auto& header : job.request.headers) {
        const std::string line = header.name + ": " + header.value;
        curl_slist* updated = curl_slist_append(flight->headers, line.c_str());
        if (updated == nullptr) {
            throw std::runtime_error("failed to allocate request headers");
        }
        flight->headers = updated;
    }

    CURL* easy = flight->easy;
    require_easy(curl_easy_setopt(easy, CURLOPT_PRIVATE, &job));
    require_easy(curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, flight->error_buffer));
    require_easy(curl_easy_setopt(easy, CURLOPT_URL, job.request.url.c_str()));
    require_easy(curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L));
    require_easy(curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L));
    require_easy(
        curl_easy_setopt(easy, CURLOPT_MAXREDIRS, static_cast<long>(options.max_redirects)));
    require_easy(
        curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, static_cast<long>(options.timeout.count())));
    require_easy(curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS,
                                  static_cast<long>(options.connect_timeout.count())));
    require_easy(curl_easy_setopt(easy, CURLOPT_USERAGENT, options.user_agent.c_str()));
    require_easy(curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, ""));
    require_easy(curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,https"));
    require_easy(curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http,https"));
    require_easy(curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, write_callback));
    require_easy(curl_easy_setopt(easy, CURLOPT_WRITEDATA, &job));
    require_easy(curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, header_callback));
    require_easy(curl_easy_setopt(easy, CURLOPT_HEADERDATA, &job));
    if (flight->headers != nullptr) {
        require_easy(curl_easy_setopt(easy, CURLOPT_HTTPHEADER, flight->headers));
    }

    const auto& method = job.request.method;
    if (method == "HEAD") {
        require_easy(curl_easy_setopt(easy, CURLOPT_NOBODY, 1L));
    } else if (method == "GET" && job.request.body.empty()) {
        require_easy(curl_easy_setopt(easy, CURLOPT_HTTPGET, 1L));
    } else {
        require_easy(curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, method.c_str()));
        require_easy(curl_easy_setopt(easy, CURLOPT_POSTFIELDS, job.request.body.data()));
        require_easy(curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE,
                                      static_cast<curl_off_t>(job.request.body.size())));
    }

    require_multi(curl_multi_add_handle(multi.get(), easy));
    flight->added = true;
    job.in_flight = true;
    return flight;
}

bool should_retry(const Job& job, CURLcode code, const RetryPolicy& policy) {
    if (job.oversized) {
        return false;
    }
    if (job.attempt >= policy.max_attempts) {
        return false;
    }
    if (!method_is_retryable(job.request.method, policy.retry_non_idempotent)) {
        return false;
    }
    if (code != CURLE_OK) {
        return is_retryable_transport(static_cast<int>(code));
    }
    return is_retryable_status(job.response.status);
}

void complete_transfer(CURLMsg& message, std::vector<std::unique_ptr<InFlight>>& active,
                       const ClientOptions& options, std::mt19937& rng) {
    CURL* easy = message.easy_handle;
    auto flight = std::ranges::find_if(active, [&](const std::unique_ptr<InFlight>& item) {
        return item != nullptr && item->easy == easy;
    });

    char* private_data = nullptr;
    curl_easy_getinfo(easy, CURLINFO_PRIVATE, &private_data);
    auto* job = reinterpret_cast<Job*>(private_data);
    if (job == nullptr) {
        if (flight != active.end()) {
            active.erase(flight);
        }
        return;
    }

    const CURLcode code = message.data.result;
    long http_status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &http_status);
    char* effective = nullptr;
    if (curl_easy_getinfo(easy, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK &&
        effective != nullptr) {
        job->response.final_url = effective;
    }

    std::string transport_error = curl_easy_strerror(code);
    if (flight != active.end() && (*flight)->error_buffer[0] != '\0') {
        transport_error = (*flight)->error_buffer;
    }

    job->response.status = static_cast<int>(http_status);
    if (job->oversized) {
        job->response.status = 0;
        job->response.body.clear();
        job->response.error = "response exceeded the maximum size";
        mark_done(*job);
    } else if (code != CURLE_OK) {
        job->response.status = 0;
        job->response.error = std::move(transport_error);
        if (should_retry(*job, code, options.retry)) {
            const auto delay = jitter(rng, backoff_delay(options.retry, job->attempt));
            job->ready_at = std::chrono::steady_clock::now() + delay;
            job->in_flight = false;
        } else {
            mark_done(*job);
        }
    } else if (http_status == 0) {
        job->response.error = "no HTTP status";
        mark_done(*job);
    } else if (should_retry(*job, code, options.retry)) {
        std::chrono::milliseconds delay = backoff_delay(options.retry, job->attempt);
        if (auto retry_after = parse_retry_after(job->response.headers)) {
            delay = *retry_after;
        } else {
            delay = jitter(rng, delay);
        }
        job->ready_at = std::chrono::steady_clock::now() + delay;
        job->in_flight = false;
    } else {
        job->response.error.clear();
        mark_done(*job);
    }

    if (flight != active.end()) {
        active.erase(flight);
    }
}

} // namespace

Client::Client(ClientOptions options) : options_(std::move(options)), rng_(std::random_device{}()) {
    if (options_.user_agent.empty()) {
        options_.user_agent = std::string("httpget/") + HTTPGET_VERSION;
    }
    if (options_.max_in_flight < 1) {
        options_.max_in_flight = 1;
    }
    if (options_.retry.max_attempts < 1) {
        options_.retry.max_attempts = 1;
    }
    if (options_.timeout.count() < 1) {
        options_.timeout = std::chrono::milliseconds(1);
    }
    if (options_.connect_timeout.count() < 1) {
        options_.connect_timeout = std::chrono::milliseconds(1);
    }
    if (options_.connect_timeout > options_.timeout) {
        options_.connect_timeout = options_.timeout;
    }
    ensure_curl();
}

std::vector<Response> Client::execute(std::vector<Request> requests) {
    ensure_curl();
    std::vector<Job> jobs;
    jobs.reserve(requests.size());
    for (auto& request : requests) {
        Job job;
        job.keep_body = options_.keep_bodies;
        job.max_bytes = options_.max_response_bytes;
        job.request = std::move(request);
        if (job.request.method.empty()) {
            job.request.method = "GET";
        }
        job.request.method = upper_copy(job.request.method);
        job.response.url = job.request.url;
        job.response.method = job.request.method;
        std::string error;
        if (!allowed_url(job.request.url, error)) {
            job.done = true;
            job.response.error = std::move(error);
            job.response.final_url = job.response.url;
        }
        jobs.push_back(std::move(job));
    }

    // The multi handle must outlive in-flight easy handles.
    Multi multi;
    std::vector<std::unique_ptr<InFlight>> active;

    auto start_ready = [&] {
        const auto now = std::chrono::steady_clock::now();
        for (auto& job : jobs) {
            if (static_cast<int>(active.size()) >= options_.max_in_flight) {
                break;
            }
            if (job.done || job.in_flight || job.ready_at > now) {
                continue;
            }
            active.push_back(start_attempt(multi, job, options_));
        }
    };

    auto reap = [&] {
        int remaining = 0;
        while (CURLMsg* message = curl_multi_info_read(multi.get(), &remaining)) {
            if (message->msg == CURLMSG_DONE) {
                complete_transfer(*message, active, options_, rng_);
            }
        }
    };

    while (true) {
        start_ready();
        if (active.empty()) {
            std::optional<std::chrono::steady_clock::time_point> next;
            bool pending = false;
            for (const auto& job : jobs) {
                if (job.done) {
                    continue;
                }
                pending = true;
                if (!next || job.ready_at < *next) {
                    next = job.ready_at;
                }
            }
            if (!pending) {
                break;
            }
            const auto wait = *next - std::chrono::steady_clock::now();
            if (wait > std::chrono::milliseconds::zero()) {
                std::this_thread::sleep_for(
                    std::min(std::chrono::duration_cast<std::chrono::milliseconds>(wait),
                             std::chrono::milliseconds(200)));
            }
            continue;
        }

        int running = 0;
        require_multi(curl_multi_perform(multi.get(), &running));
        reap();
        start_ready();
        if (active.empty()) {
            continue;
        }
        int descriptors = 0;
        require_multi(curl_multi_poll(multi.get(), nullptr, 0, 200, &descriptors));
    }

    std::vector<Response> responses;
    responses.reserve(jobs.size());
    for (auto& job : jobs) {
        if (job.response.final_url.empty()) {
            job.response.final_url = job.response.url;
        }
        responses.push_back(std::move(job.response));
    }
    return responses;
}

} // namespace httpget
