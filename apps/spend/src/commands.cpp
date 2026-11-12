#include "spend/commands.hpp"

#include "spend/format.hpp"
#include "spend/parse.hpp"
#include "spend/store.hpp"

#include <CLI/CLI.hpp>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace spend {
namespace {

class UsageError : public std::runtime_error {
public:
    explicit UsageError(const std::string& message) : std::runtime_error(message) {}
};

struct DateFlags {
    std::string month;
    std::string from;
    std::string to;
    std::string category;
};

void add_date_flags(CLI::App* command, DateFlags& flags) {
    command->add_option("--month", flags.month, "Restrict to a month, YYYY-MM");
    command->add_option("--from", flags.from, "First day, YYYY-MM-DD, inclusive");
    command->add_option("--to", flags.to, "Last day, YYYY-MM-DD, inclusive");
    command->add_option("-c,--category", flags.category, "Category");
}

Filter resolve_filter(const DateFlags& flags, int limit) {
    if (!flags.month.empty() && (!flags.from.empty() || !flags.to.empty())) {
        throw UsageError("use either --month or --from/--to");
    }
    Filter filter;
    filter.limit = limit;
    if (!flags.category.empty()) {
        auto category = parse_category(flags.category);
        if (!category) {
            throw UsageError("invalid category");
        }
        filter.category = std::move(*category);
    }
    if (!flags.month.empty()) {
        auto range = parse_month(flags.month);
        if (!range) {
            throw UsageError("--month must be YYYY-MM");
        }
        filter.from = range->from;
        filter.to = range->to;
    }
    if (!flags.from.empty()) {
        auto date = parse_date(flags.from);
        if (!date) {
            throw UsageError("--from must be a real date, YYYY-MM-DD");
        }
        filter.from = std::move(*date);
    }
    if (!flags.to.empty()) {
        auto date = parse_date(flags.to);
        if (!date) {
            throw UsageError("--to must be a real date, YYYY-MM-DD");
        }
        filter.to = std::move(*date);
    }
    if (filter.from && filter.to && *filter.from > *filter.to) {
        throw UsageError("--from is after --to");
    }
    return filter;
}

std::filesystem::path database_path(const std::string& flag, const Environment& environment) {
    if (!flag.empty()) {
        return flag;
    }
    if (environment.database && !environment.database->empty()) {
        return *environment.database;
    }
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / "spend" / "spend.db";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
        return std::filesystem::path(home) / ".local" / "share" / "spend" / "spend.db";
    }
    return "spend.db";
}

void ensure_parent(const std::filesystem::path& path) {
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
}

std::string require_note(std::string_view text) {
    const auto begin = text.find_first_not_of(" \t");
    const auto end = text.find_last_not_of(" \t");
    if (begin == std::string_view::npos) {
        throw UsageError("note cannot be empty");
    }
    auto trimmed = text.substr(begin, end - begin + 1);
    if (trimmed.size() > 500) {
        throw UsageError("note is longer than 500 characters");
    }
    return std::string(trimmed);
}

} // namespace

int run(const std::vector<std::string>& args, const Environment& environment, std::ostream& out,
        std::ostream& err) {
    CLI::App app{"spend records expenses in a local SQLite database"};
    app.set_version_flag("-V,--version", std::string("spend ") + SPEND_VERSION);
    app.require_subcommand(1);
    app.footer("Examples:\n"
               "  spend --db spend.db add 4.75 \"bus\" --category transit\n"
               "  spend --db spend.db list --month 2026-11\n"
               "  spend --db spend.db summary\n"
               "  spend --db spend.db export > expenses.csv\n"
               "Amounts are decimal major units. The database stores integer minor units.");

    std::string db_flag;
    app.add_option("--db", db_flag,
                   "SQLite database path (default: $XDG_DATA_HOME/spend/spend.db)");

    std::string add_amount;
    std::string add_note;
    std::string add_category = "general";
    std::string add_date;
    std::string add_currency = "USD";
    auto* add = app.add_subcommand("add", "Record an expense");
    add->add_option("amount", add_amount, "Amount, for example 12.50 or $4")->required();
    add->add_option("note", add_note, "What the expense was")->required();
    add->add_option("-c,--category", add_category, "Category")->default_val("general");
    add->add_option("-d,--date", add_date, "Date YYYY-MM-DD (default: today)");
    add->add_option("--currency", add_currency, "Three-letter currency code")->default_val("USD");

    DateFlags list_flags;
    int list_limit = 50;
    auto* list = app.add_subcommand("list", "List expenses, newest first");
    add_date_flags(list, list_flags);
    list->add_option("-n,--limit", list_limit, "Maximum rows")
        ->default_val(50)
        ->check(CLI::Range(1, 1000));

    DateFlags summary_flags;
    auto* summary = app.add_subcommand("summary", "Totals grouped by currency and category");
    add_date_flags(summary, summary_flags);

    std::int64_t remove_id = 0;
    auto* remove = app.add_subcommand("remove", "Delete an expense by id");
    remove->add_option("id", remove_id, "Expense id")->required()->check(CLI::PositiveNumber);

    std::int64_t edit_id = 0;
    std::string edit_amount;
    std::string edit_note;
    std::string edit_category;
    std::string edit_date;
    std::string edit_currency;
    auto* edit = app.add_subcommand("edit", "Change one or more fields on an expense");
    edit->add_option("id", edit_id, "Expense id")->required()->check(CLI::PositiveNumber);
    edit->add_option("-a,--amount", edit_amount, "New amount");
    edit->add_option("-n,--note", edit_note, "New note");
    edit->add_option("-c,--category", edit_category, "New category");
    edit->add_option("-d,--date", edit_date, "New date YYYY-MM-DD");
    edit->add_option("--currency", edit_currency, "New currency");

    auto* categories =
        app.add_subcommand("categories", "List categories and how often they are used");

    DateFlags export_flags;
    auto* export_cmd = app.add_subcommand("export", "Write matching expenses as CSV on stdout");
    add_date_flags(export_cmd, export_flags);

    // Parent options (--db) belong before the subcommand. fallthrough() in CLI11 2.7
    // also lets the parent swallow the subcommand's positionals, so it stays off.

    try {
        // CLI11 pops arguments from the back, matching parse(argc, argv). Copy with
        // indexes: assigning from reverse iterators trips -Wnull-dereference on GCC -O3.
        std::vector<std::string> cli_args;
        if (args.size() > 1) {
            cli_args.reserve(args.size() - 1);
            for (std::size_t index = args.size(); index-- > 1;) {
                cli_args.push_back(args[index]);
            }
        }
        app.parse(cli_args);
    } catch (const CLI::ParseError& error) {
        const int code = app.exit(error, out, err);
        return code == 0 ? 0 : 2;
    }

    try {
        const auto path = database_path(db_flag, environment);
        ensure_parent(path);
        auto db = sqlitepp::Database::open(path);
        migrate(db);
        Store store(db);

        if (add->parsed()) {
            auto amount = parse_amount(add_amount);
            if (!amount) {
                throw UsageError("amount must be a positive value with at most two decimal places");
            }
            auto category = parse_category(add_category);
            if (!category) {
                throw UsageError("invalid category");
            }
            auto currency = parse_currency(add_currency);
            if (!currency) {
                throw UsageError("currency must be three letters");
            }
            std::string date = add_date.empty() ? today_local_date() : add_date;
            auto parsed_date = parse_date(date);
            if (!parsed_date) {
                throw UsageError("date must be a real date, YYYY-MM-DD");
            }
            NewExpense expense;
            expense.amount_cents = *amount;
            expense.currency = *currency;
            expense.category = *category;
            expense.note = require_note(add_note);
            expense.spent_on = *parsed_date;
            out << "added " << format_expense(store.add(expense));
            return 0;
        }

        if (list->parsed()) {
            const Filter filter = resolve_filter(list_flags, list_limit);
            out << format_list(store.list(filter));
            return 0;
        }

        if (summary->parsed()) {
            const Filter filter = resolve_filter(summary_flags, 0);
            out << format_summary(store.summary(filter), describe_range(filter));
            return 0;
        }

        if (remove->parsed()) {
            if (!store.remove(remove_id)) {
                err << "spend: no expense with id " << remove_id << "\n";
                return 1;
            }
            out << "removed " << remove_id << "\n";
            return 0;
        }

        if (edit->parsed()) {
            if (edit_amount.empty() && edit_note.empty() && edit_category.empty() &&
                edit_date.empty() && edit_currency.empty()) {
                throw UsageError("edit requires at least one field to change");
            }
            ExpensePatch patch;
            if (!edit_amount.empty()) {
                auto amount = parse_amount(edit_amount);
                if (!amount) {
                    throw UsageError(
                        "amount must be a positive value with at most two decimal places");
                }
                patch.amount_cents = *amount;
            }
            if (!edit_note.empty()) {
                patch.note = require_note(edit_note);
            }
            if (!edit_category.empty()) {
                auto category = parse_category(edit_category);
                if (!category) {
                    throw UsageError("invalid category");
                }
                patch.category = std::move(*category);
            }
            if (!edit_date.empty()) {
                auto date = parse_date(edit_date);
                if (!date) {
                    throw UsageError("date must be a real date, YYYY-MM-DD");
                }
                patch.spent_on = std::move(*date);
            }
            if (!edit_currency.empty()) {
                auto currency = parse_currency(edit_currency);
                if (!currency) {
                    throw UsageError("currency must be three letters");
                }
                patch.currency = std::move(*currency);
            }
            auto updated = store.update(edit_id, patch);
            if (!updated) {
                err << "spend: no expense with id " << edit_id << "\n";
                return 1;
            }
            out << "updated " << format_expense(*updated);
            return 0;
        }

        if (categories->parsed()) {
            out << format_categories(store.categories());
            return 0;
        }

        if (export_cmd->parsed()) {
            Filter filter = resolve_filter(export_flags, 10000);
            out << format_csv(store.list(filter));
            return 0;
        }

        err << "spend: no command selected\n";
        return 2;
    } catch (const UsageError& error) {
        err << "spend: " << error.what() << "\n";
        return 2;
    } catch (const sqlitepp::Error& error) {
        err << "spend: database error: " << error.what() << "\n";
        return 1;
    } catch (const std::exception& error) {
        err << "spend: " << error.what() << "\n";
        return 1;
    }
}

} // namespace spend
