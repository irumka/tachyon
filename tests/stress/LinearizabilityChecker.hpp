#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_set>
#include <vector>

enum class OpType : uint8_t {
    push,
    pop
};

enum class StructureKind : uint8_t {
    fifoQueue,
    lifoStack
};

struct OpEvent {
    uint64_t invoke = 0;
    uint64_t response = 0;
    OpType type = OpType::push;
    int64_t value = 0;
    bool success = false;
};

class LinearizabilityChecker {
    StructureKind kind_;
    size_t maxCapacity_;
    std::vector<OpEvent> ops_;
    std::vector<uint8_t> used_;
    std::vector<int64_t> state_;
    std::unordered_set<std::string> visited_;

    [[nodiscard]] std::string makeKey() const {
        std::string key;
        key.reserve(used_.size() + state_.size() * sizeof(int64_t) + 1);
        for (uint8_t u : used_) {
            key.push_back(static_cast<char>(u));
        }
        key.push_back('|');
        const auto* bytes = reinterpret_cast<const char*>(state_.data());
        key.append(bytes, state_.size() * sizeof(int64_t));
        return key;
    }

    bool search(size_t doneCount) {
        if (doneCount == ops_.size()) {
            return true;
        }

        std::string key = makeKey();
        if (!visited_.insert(key).second) {
            return false;
        }

        uint64_t minResponse = std::numeric_limits<uint64_t>::max();
        for (size_t i = 0; i < ops_.size(); ++i) {
            if (!used_[i] && ops_[i].response < minResponse) {
                minResponse = ops_[i].response;
            }
        }

        for (size_t i = 0; i < ops_.size(); ++i) {
            if (used_[i] || ops_[i].invoke > minResponse) {
                continue;
            }

            const OpEvent& op = ops_[i];
            if (op.type == OpType::push) {
                if (op.success) {
                    if (state_.size() >= maxCapacity_) {
                        continue;
                    }
                    used_[i] = 1;
                    state_.push_back(op.value);
                    if (search(doneCount + 1)) {
                        return true;
                    }
                    state_.pop_back();
                    used_[i] = 0;
                } else {
                    if (state_.size() < maxCapacity_) {
                        continue;
                    }
                    used_[i] = 1;
                    if (search(doneCount + 1)) {
                        return true;
                    }
                    used_[i] = 0;
                }
            } else {
                if (op.success) {
                    if (state_.empty()) {
                        continue;
                    }
                    if (kind_ == StructureKind::fifoQueue) {
                        if (state_.front() != op.value) {
                            continue;
                        }
                        used_[i] = 1;
                        int64_t saved = state_.front();
                        state_.erase(state_.begin());
                        if (search(doneCount + 1)) {
                            return true;
                        }
                        state_.insert(state_.begin(), saved);
                        used_[i] = 0;
                    } else {
                        if (state_.back() != op.value) {
                            continue;
                        }
                        used_[i] = 1;
                        int64_t saved = state_.back();
                        state_.pop_back();
                        if (search(doneCount + 1)) {
                            return true;
                        }
                        state_.push_back(saved);
                        used_[i] = 0;
                    }
                } else {
                    if (!state_.empty()) {
                        continue;
                    }
                    used_[i] = 1;
                    if (search(doneCount + 1)) {
                        return true;
                    }
                    used_[i] = 0;
                }
            }
        }

        return false;
    }

public:
    explicit LinearizabilityChecker(StructureKind kind, size_t maxCapacity = std::numeric_limits<size_t>::max()) noexcept
        : kind_(kind), maxCapacity_(maxCapacity) {
    }

    [[nodiscard]] bool check(const std::vector<OpEvent>& ops) {
        ops_ = ops;
        used_.assign(ops_.size(), 0);
        state_.clear();
        visited_.clear();
        return search(0);
    }
};
