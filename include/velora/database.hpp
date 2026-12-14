#pragma once

#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "json.hpp"

namespace velora {

using Row = JsonObject;

inline std::string utc_now_iso() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    gmtime_r(&t, &tm);
    std::ostringstream os;
    os << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    return os.str();
}

/// Thread-safe relational table store, QueryBuilder, and Eloquent-style Model (Timestamps + SoftDeletes + Pagination).
class DatabaseManager {
public:
    struct Table {
        long long auto_inc = 0;
        std::vector<Row> rows;
    };

    void create_table(const std::string& name) {
        std::lock_guard lock(mu_);
        tables_.try_emplace(name);
    }

    bool has_table(const std::string& name) const {
        std::lock_guard lock(mu_);
        return tables_.count(name) > 0;
    }

    void drop_if_exists(const std::string& name) {
        std::lock_guard lock(mu_);
        tables_.erase(name);
    }

    class QueryBuilder {
    public:
        QueryBuilder(DatabaseManager& db, std::string table) : db_(db), table_(std::move(table)) {}

        QueryBuilder& where(const std::string& col, const JsonValue& val) {
            wheres_.emplace_back(col, val);
            return *this;
        }

        QueryBuilder& where_null(const std::string& col) {
            null_cols_.push_back(col);
            return *this;
        }

        QueryBuilder& latest(const std::string& col = "id") {
            order_col_ = col;
            desc_ = true;
            return *this;
        }

        std::vector<Row> get() const {
            std::lock_guard lock(db_.mu_);
            auto it = db_.tables_.find(table_);
            if (it == db_.tables_.end()) throw std::runtime_error("Table does not exist: " + table_);
            std::vector<Row> out;
            for (const auto& r : it->second.rows) {
                if (matches(r)) out.push_back(r);
            }
            if (!order_col_.empty()) {
                std::stable_sort(out.begin(), out.end(), [&](const Row& a, const Row& b) {
                    auto va = a.count(order_col_) ? a.at(order_col_).as_string() : "";
                    auto vb = b.count(order_col_) ? b.at(order_col_).as_string() : "";
                    return desc_ ? (va > vb) : (va < vb);
                });
            }
            return out;
        }

        std::optional<Row> first() const {
            auto rows = get();
            if (rows.empty()) return std::nullopt;
            return rows.front();
        }

        int count() const { return static_cast<int>(get().size()); }

        JsonObject paginate(int per_page = 15, int page = 1) const {
            auto all = get();
            int safe_per = std::max(1, per_page);
            int safe_page = std::max(1, page);
            int total = static_cast<int>(all.size());
            int last_page = std::max(1, (total + safe_per - 1) / safe_per);
            int start = (safe_page - 1) * safe_per;
            JsonArray items;
            for (int i = start; i < total && i < start + safe_per; ++i) {
                items.emplace_back(all[i]);
            }
            return JsonObject{
                {"data", JsonValue(std::move(items))},
                {"meta", JsonValue(JsonObject{
                    {"total", total}, {"per_page", safe_per}, {"current_page", safe_page}, {"last_page", last_page}
                })}
            };
        }

        Row insert(Row data) {
            std::lock_guard lock(db_.mu_);
            auto it = db_.tables_.find(table_);
            if (it == db_.tables_.end()) throw std::runtime_error("Table does not exist: " + table_);
            if (!data.count("id")) {
                data["id"] = JsonValue(++it->second.auto_inc);
            }
            it->second.rows.push_back(data);
            return data;
        }

        int update(const Row& updates) {
            std::lock_guard lock(db_.mu_);
            auto it = db_.tables_.find(table_);
            if (it == db_.tables_.end()) throw std::runtime_error("Table does not exist: " + table_);
            int cnt = 0;
            for (auto& r : it->second.rows) {
                if (matches(r)) {
                    for (const auto& [k, v] : updates) r[k] = v;
                    ++cnt;
                }
            }
            return cnt;
        }

        int erase() {
            std::lock_guard lock(db_.mu_);
            auto it = db_.tables_.find(table_);
            if (it == db_.tables_.end()) throw std::runtime_error("Table does not exist: " + table_);
            auto& rows = it->second.rows;
            auto before = rows.size();
            rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Row& r) { return matches(r); }), rows.end());
            return static_cast<int>(before - rows.size());
        }

    private:
        bool matches(const Row& r) const {
            for (const auto& nc : null_cols_) {
                if (r.count(nc) && !r.at(nc).is_null()) return false;
            }
            for (const auto& [k, v] : wheres_) {
                if (!r.count(k) || r.at(k).as_string() != v.as_string()) return false;
            }
            return true;
        }

        DatabaseManager& db_;
        std::string table_;
        std::vector<std::pair<std::string, JsonValue>> wheres_;
        std::vector<std::string> null_cols_;
        std::string order_col_;
        bool desc_ = false;
    };

    QueryBuilder table(const std::string& name) { return QueryBuilder(*this, name); }

private:
    mutable std::mutex mu_;
    std::unordered_map<std::string, Table> tables_;
};

class Model {
public:
    Model(DatabaseManager& db, std::string table, std::vector<std::string> hidden = {}, bool soft_deletes = false)
        : db_(db), table_(std::move(table)), hidden_(std::move(hidden)), soft_deletes_(soft_deletes) {}

    DatabaseManager::QueryBuilder query() {
        auto q = db_.table(table_);
        if (soft_deletes_) q.where_null("deleted_at");
        return q;
    }

    Row create(Row input) {
        auto now = utc_now_iso();
        if (!input.count("created_at")) input["created_at"] = now;
        if (!input.count("updated_at")) input["updated_at"] = now;
        return db_.table(table_).insert(std::move(input));
    }

    std::optional<Row> find(long long id) {
        return query().where("id", JsonValue(id)).first();
    }

    std::optional<Row> update_by_id(long long id, Row updates) {
        updates["updated_at"] = utc_now_iso();
        query().where("id", JsonValue(id)).update(updates);
        return find(id);
    }

    bool soft_or_hard_delete(long long id) {
        if (!find(id).has_value()) return false;
        if (soft_deletes_) {
            db_.table(table_).where("id", JsonValue(id)).update({{"deleted_at", utc_now_iso()}});
        } else {
            db_.table(table_).where("id", JsonValue(id)).erase();
        }
        return true;
    }

    Row sanitize(Row row) const {
        for (const auto& h : hidden_) row.erase(h);
        return row;
    }

private:
    DatabaseManager& db_;
    std::string table_;
    std::vector<std::string> hidden_;
    bool soft_deletes_;
};

} // namespace velora
