#pragma once
// The reader and writer of savestates (savestate.cpp): each part of the engine saves and loads
// its state through the same function, field by field, in a fixed order.
//
// Copyright (c) 2026 NassCT. The same design as StateIo of IE Recomp's DS engine (MIT).
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

namespace state {

class Io {
public:
    Io(std::vector<uint8_t> &data, bool loading) : data_(data), loading_(loading) {}
    bool loading() const { return loading_; }
    bool saving() const { return !loading_; }
    size_t size() const { return loading_ ? pos_ : data_.size(); }
    bool ok() const { return error_.empty(); }
    const std::string &error() const { return error_; }
    void fail(const std::string &why) {
        if (error_.empty()) error_ = why;
    }

    // A part of the state starts here. The rewind compares each with the same one of the state before, so one that
    // changes size does not make all that follows look different. `parts` gets where they start, when saving.
    std::vector<size_t> *parts = nullptr;
    void part() {
        if (parts && !loading_ && ok()) parts->push_back(data_.size());
    }

    void bytes(void *p, size_t n) {
        if (!ok() || n == 0) return;
        if (!loading_) {
            const uint8_t *b = static_cast<const uint8_t *>(p);
            data_.insert(data_.end(), b, b + n);
        } else if (n > data_.size() - pos_) {
            fail("truncated");
        } else {
            std::memcpy(p, data_.data() + pos_, n);
            pos_ += n;
        }
    }
    template <class T> void value(T &v) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes(&v, sizeof v);
    }
    // a bool as one byte (0 or 1)
    void flag(bool &b) {
        uint8_t v = b ? 1 : 0;
        value(v);
        if (loading_) {
            if (v > 1) fail("bad flag");
            b = v != 0;
        }
    }
    template <class T> void vector(std::vector<T> &v) {
        static_assert(std::is_trivially_copyable_v<T>);
        uint64_t n = v.size();
        value(n);
        if (loading_) {
            if (!ok() || n > (data_.size() - pos_) / (sizeof(T) ? sizeof(T) : 1)) return fail("truncated");
            v.resize(size_t(n));
        }
        bytes(v.data(), size_t(n) * sizeof(T));
    }
    template <class T> void deque(std::deque<T> &d) {
        std::vector<T> v(d.begin(), d.end());
        vector(v);
        if (loading_) d.assign(v.begin(), v.end());
    }
    void string(std::string &s) {
        uint64_t n = s.size();
        value(n);
        if (loading_) {
            if (!ok() || n > data_.size() - pos_) return fail("truncated");
            s.resize(size_t(n));
        }
        bytes(s.data(), s.size());
    }
    template <class K, class V> void map(std::map<K, V> &m) {
        static_assert(std::is_trivially_copyable_v<K> && std::is_trivially_copyable_v<V>);
        uint64_t n = m.size();
        value(n);
        if (loading_) {
            m.clear();
            for (uint64_t i = 0; i < n && ok(); i++) {
                K k{};
                V v{};
                value(k);
                value(v);
                m[k] = v;
            }
        } else {
            for (auto &[k, v] : m) {
                K kk = k;
                value(kk);
                value(v);
            }
        }
    }
    // A four-character marker between parts; a mismatch on load names the part that went out of step.
    void section(const char (&tag)[5]) {
        char got[4];
        std::memcpy(got, tag, 4);
        bytes(got, 4);
        if (loading_ && ok() && std::memcmp(got, tag, 4) != 0) fail(std::string("section ") + tag + " is not in its place");
    }

    // Loading must leave the disk as it is: a file the game had open is opened only when it is there, whole and
    // in the data folder; the load fails otherwise. Without it, a missing file is made again, empty, and a save
    // that needs it is repaired (the quick slots).
    bool disk_untouched = false;

    // tables of the parts of the engine for one savestate (kernel objects, dynamic services)
    void *kernel = nullptr;
    void *services = nullptr;

private:
    std::vector<uint8_t> &data_;
    bool loading_;
    size_t pos_ = 0;
    std::string error_;
};

} // namespace state
