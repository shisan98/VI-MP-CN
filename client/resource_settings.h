// Resource-owned F2 settings. Menu input may arrive outside the script tick.
#pragma once
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace resource_settings {

constexpr size_t kPerResource = 16;
constexpr size_t kTotal = 128;
constexpr size_t kPending = 128;
constexpr const char* kKvpPrefix = "__vimp_setting:";

struct Row {
    std::string resource, name, label;
    bool value = false;
    uint64_t id = 0;
};

class Registry {
public:
    const char* add(const std::string& resource, const std::string& name, const std::string& label, bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t count = 0;
        for (const auto& row : rows_) {
            if (row.resource != resource) continue;
            if (row.name == name) return "setting already registered";
            ++count;
        }
        if (count >= kPerResource || rows_.size() >= kTotal) return "setting limit reached";
        rows_.push_back({resource, name, label, value, ++nextId_});
        return nullptr;
    }

    std::vector<Row> rows() {
        std::lock_guard<std::mutex> lock(mutex_);
        return rows_;
    }

    bool value(const std::string& resource, const std::string& name, bool& out) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& row : rows_)
            if (row.resource == resource && row.name == name) { out = row.value; return true; }
        return false;
    }

    bool toggle(uint64_t id) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pending_.size() >= kPending ||
            std::none_of(rows_.begin(), rows_.end(), [id](const Row& row) { return row.id == id; })) return false;
        pending_.push_back(id);
        return true;
    }

    bool next(Row& changed) {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!pending_.empty()) {
            const uint64_t id = pending_.front();
            pending_.erase(pending_.begin());
            for (auto& row : rows_) {
                if (row.id != id) continue;
                row.value = !row.value;
                changed = row;
                return true;
            }
        }
        return false;
    }

    void remove(const std::string& resource) {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [&](uint64_t id) {
            return std::any_of(rows_.begin(), rows_.end(), [&](const Row& row) {
                return row.resource == resource && row.id == id;
            });
        }), pending_.end());
        rows_.erase(std::remove_if(rows_.begin(), rows_.end(), [&](const Row& row) {
            return row.resource == resource;
        }), rows_.end());
    }

private:
    std::mutex mutex_;
    std::vector<Row> rows_;
    std::vector<uint64_t> pending_;
    uint64_t nextId_ = 0;
};

}  // namespace resource_settings
