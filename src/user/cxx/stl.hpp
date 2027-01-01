/* WindClone — minimal STL subset for freestanding C++ user programs.
 *
 * WindClone userland has no libstdc++. This header gives C++ programs the
 * pieces that pay off at that layer, without pulling in a hosted library:
 *
 *   templates   : vector<T>, string, optional<T>, array<T,N>, pair<A,B>,
 *                 unique_ptr<T>, make_unique<T, Args...>, swap<T>
 *   iterators   : begin()/end() on every container (raw pointers) and the
 *                 iterator algorithms find/count/fill/copy/equal/sort
 *   exceptions  : out_of_range from at(), logic_error from optional::value(),
 *                 bad_alloc from a refused allocation, caught by base class
 *   algorithms  : min/max/clamp, sort (insertion), copy, equal, fill
 *
 * Everything is header-only and uses only operator new/delete supplied by
 * src/user/cxx/runtime.cpp. The class names live in namespace wcxx (not std)
 * so a build can never silently pick up a libstdc++ symbol.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_CXX_STL_HPP
#define WINDCLONE_CXX_STL_HPP

#include <stddef.h>
#include <initializer_list>
#include "exception.hpp"

namespace wcxx {

/* ---- move / swap ------------------------------------------------------ */

template <typename T>
struct remove_reference { typedef T type; };
template <typename T>
struct remove_reference<T &> { typedef T type; };
template <typename T>
struct remove_reference<T &&> { typedef T type; };

template <typename T>
typename remove_reference<T>::type &&move(T &&v) noexcept
{
    return static_cast<typename remove_reference<T>::type &&>(v);
}

template <typename T>
void swap(T &a, T &b)
{
    T t = static_cast<T &&>(a);
    a = static_cast<T &&>(b);
    b = static_cast<T &&>(t);
}

/* ---- pair ------------------------------------------------------------- */

template <typename A, typename B>
struct pair {
    A first;
    B second;
    pair() : first(), second() {}
    pair(const A &a, const B &b) : first(a), second(b) {}
};

template <typename A, typename B>
pair<A, B> make_pair(const A &a, const B &b)
{
    return pair<A, B>(a, b);
}

/* ---- array<T, N> ------------------------------------------------------ */

template <typename T, size_t N>
class array {
public:
    typedef T *iterator;
    typedef const T *const_iterator;

    size_t size() const { return N; }
    bool empty() const { return N == 0; }
    T *data() { return d_; }
    const T *data() const { return d_; }
    T &operator[](size_t i) { return d_[i]; }
    const T &operator[](size_t i) const { return d_[i]; }
    T &at(size_t i)
    {
        if (i >= N)
            throw out_of_range("array::at");
        return d_[i];
    }
    const T &at(size_t i) const
    {
        if (i >= N)
            throw out_of_range("array::at");
        return d_[i];
    }
    T &front() { return d_[0]; }
    T &back() { return d_[N - 1]; }
    iterator begin() { return d_; }
    iterator end() { return d_ + N; }
    const_iterator begin() const { return d_; }
    const_iterator end() const { return d_ + N; }

    T d_[N];
};

/* ---- vector<T> -------------------------------------------------------- */

template <typename T>
class vector {
public:
    typedef T value_type;
    typedef T *iterator;
    typedef const T *const_iterator;

    vector() : p_(nullptr), n_(0), cap_(0) {}

    explicit vector(size_t n) : p_(nullptr), n_(0), cap_(0)
    {
        if (n != 0)
            grow_to(n);
        n_ = n;
    }

    vector(std::initializer_list<T> list) : p_(nullptr), n_(0), cap_(0)
    {
        reserve(list.size());
        for (const T &v : list)
            push_back(v);
    }

    vector(const vector &other) : p_(nullptr), n_(0), cap_(0)
    {
        if (other.n_ != 0)
            grow_to(other.n_);
        for (size_t i = 0; i < other.n_; i++)
            p_[i] = other.p_[i];
        n_ = other.n_;
    }

    vector(vector &&other) noexcept : p_(other.p_), n_(other.n_), cap_(other.cap_)
    {
        other.p_ = nullptr;
        other.n_ = 0;
        other.cap_ = 0;
    }

    ~vector() { delete[] p_; }

    vector &operator=(const vector &other)
    {
        if (this != &other) {
            clear();
            reserve(other.n_);
            for (size_t i = 0; i < other.n_; i++)
                push_back(other.p_[i]);
        }
        return *this;
    }

    vector &operator=(vector &&other) noexcept
    {
        if (this != &other) {
            delete[] p_;
            p_ = other.p_;
            n_ = other.n_;
            cap_ = other.cap_;
            other.p_ = nullptr;
            other.n_ = 0;
            other.cap_ = 0;
        }
        return *this;
    }

    size_t size() const { return n_; }
    bool empty() const { return n_ == 0; }
    size_t capacity() const { return cap_; }
    T *data() { return p_; }
    const T *data() const { return p_; }

    void reserve(size_t want)
    {
        if (want <= cap_)
            return;
        T *np = new T[want];
        if (np == nullptr)
            throw bad_alloc();
        for (size_t i = 0; i < n_; i++)
            np[i] = static_cast<T &&>(p_[i]);
        delete[] p_;
        p_ = np;
        cap_ = want;
    }

    void clear() { n_ = 0; }

    void push_back(const T &v)
    {
        ensure(n_ + 1);
        p_[n_] = v;
        n_++;
    }

    void push_back(T &&v)
    {
        ensure(n_ + 1);
        p_[n_] = static_cast<T &&>(v);
        n_++;
    }

    void pop_back()
    {
        if (n_ != 0)
            n_--;
    }

    T &operator[](size_t i) { return p_[i]; }
    const T &operator[](size_t i) const { return p_[i]; }

    T &at(size_t i)
    {
        if (i >= n_)
            throw out_of_range("vector::at");
        return p_[i];
    }
    const T &at(size_t i) const
    {
        if (i >= n_)
            throw out_of_range("vector::at");
        return p_[i];
    }

    T &front() { return p_[0]; }
    T &back() { return p_[n_ - 1]; }
    const T &front() const { return p_[0]; }
    const T &back() const { return p_[n_ - 1]; }

    iterator begin() { return p_; }
    iterator end() { return p_ + n_; }
    const_iterator begin() const { return p_; }
    const_iterator end() const { return p_ + n_; }

private:
    void grow_to(size_t want)
    {
        T *np = new T[want];
        if (np == nullptr)
            throw bad_alloc();
        delete[] p_;
        p_ = np;
        cap_ = want;
    }

    void ensure(size_t want)
    {
        if (want <= cap_)
            return;
        size_t nc = cap_ == 0 ? 4 : cap_ * 2;
        while (nc < want)
            nc *= 2;
        reserve(nc);
    }

    T *p_;
    size_t n_;
    size_t cap_;
};

/* ---- string ----------------------------------------------------------- */

class string {
public:
    static constexpr size_t npos = static_cast<size_t>(-1);
    typedef char *iterator;
    typedef const char *const_iterator;

    string() : p_(nullptr), n_(0), cap_(0) {}

    string(const char *s) : p_(nullptr), n_(0), cap_(0)
    {
        if (s != nullptr) {
            size_t len = 0;
            while (s[len] != '\0')
                len++;
            append(s, len);
        }
    }

    string(const char *s, size_t n) : p_(nullptr), n_(0), cap_(0) { append(s, n); }

    string(size_t n, char c) : p_(nullptr), n_(0), cap_(0)
    {
        reserve(n + 1);
        for (size_t i = 0; i < n; i++)
            p_[i] = c;
        n_ = n;
        p_[n_] = '\0';
    }

    string(const string &other) : p_(nullptr), n_(0), cap_(0) { append(other.p_, other.n_); }

    string(string &&other) noexcept : p_(other.p_), n_(other.n_), cap_(other.cap_)
    {
        other.p_ = nullptr;
        other.n_ = 0;
        other.cap_ = 0;
    }

    ~string() { delete[] p_; }

    string &operator=(const string &other)
    {
        if (this != &other) {
            n_ = 0;
            append(other.p_, other.n_);
        }
        return *this;
    }

    string &operator=(string &&other) noexcept
    {
        if (this != &other) {
            delete[] p_;
            p_ = other.p_;
            n_ = other.n_;
            cap_ = other.cap_;
            other.p_ = nullptr;
            other.n_ = 0;
            other.cap_ = 0;
        }
        return *this;
    }

    static string from_long(long long v)
    {
        char tmp[24];
        size_t n = 0;
        unsigned long long mag;
        bool neg = v < 0;
        mag = neg ? 0ULL - static_cast<unsigned long long>(v)
                  : static_cast<unsigned long long>(v);
        if (mag == 0)
            tmp[n++] = '0';
        while (mag > 0) {
            tmp[n++] = static_cast<char>('0' + (mag % 10ULL));
            mag /= 10ULL;
        }
        string r;
        if (neg)
            r.push_back('-');
        while (n > 0)
            r.push_back(tmp[--n]);
        return r;
    }

    size_t size() const { return n_; }
    size_t length() const { return n_; }
    bool empty() const { return n_ == 0; }
    size_t capacity() const { return cap_ == 0 ? 0 : cap_ - 1; }
    const char *c_str() const { return p_ == nullptr ? "" : p_; }
    char *data() { return p_; }

    void clear()
    {
        n_ = 0;
        if (p_ != nullptr)
            p_[0] = '\0';
    }

    void reserve(size_t want)
    {
        size_t need = want + 1;
        if (need <= cap_)
            return;
        char *np = new char[need];
        if (np == nullptr)
            throw bad_alloc();
        for (size_t i = 0; i < n_; i++)
            np[i] = p_[i];
        np[n_] = '\0';
        delete[] p_;
        p_ = np;
        cap_ = need;
    }

    string &append(const char *s, size_t n)
    {
        if (s == nullptr || n == 0)
            return *this;
        reserve(n_ + n);
        if (n_ + n >= cap_)
            throw bad_alloc();
        for (size_t i = 0; i < n; i++)
            p_[n_ + i] = s[i];
        n_ += n;
        p_[n_] = '\0';
        return *this;
    }

    string &append(const char *s)
    {
        size_t len = 0;
        while (s != nullptr && s[len] != '\0')
            len++;
        return append(s, len);
    }

    string &append(const string &other) { return append(other.c_str(), other.size()); }

    string &operator+=(const string &other) { return append(other); }
    string &operator+=(const char *s) { return append(s); }
    string &operator+=(char c)
    {
        push_back(c);
        return *this;
    }

    void push_back(char c)
    {
        reserve(n_ + 1);
        if (n_ + 1 >= cap_)
            throw bad_alloc();
        p_[n_++] = c;
        p_[n_] = '\0';
    }

    string substr(size_t pos, size_t count = npos) const
    {
        if (pos >= n_)
            return string();
        size_t end = n_;
        if (count != npos && pos + count < end)
            end = pos + count;
        return string(c_str() + pos, end - pos);
    }

    size_t find(const char *needle, size_t from = 0) const
    {
        if (needle == nullptr)
            return npos;
        size_t nl = 0;
        while (needle[nl] != '\0')
            nl++;
        if (nl == 0)
            return from <= n_ ? from : npos;
        if (nl > n_)
            return npos;
        for (size_t i = from; i + nl <= n_; i++) {
            size_t k = 0;
            while (k < nl && p_[i + k] == needle[k])
                k++;
            if (k == nl)
                return i;
        }
        return npos;
    }

    int compare(const string &other) const
    {
        size_t m = n_ < other.n_ ? n_ : other.n_;
        for (size_t i = 0; i < m; i++) {
            if (p_[i] != other.p_[i])
                return static_cast<unsigned char>(p_[i]) -
                       static_cast<unsigned char>(other.p_[i]);
        }
        if (n_ < other.n_)
            return -1;
        if (n_ > other.n_)
            return 1;
        return 0;
    }

    char &operator[](size_t i) { return p_[i]; }
    const char &operator[](size_t i) const { return p_[i]; }

    char &at(size_t i)
    {
        if (i >= n_)
            throw out_of_range("string::at");
        return p_[i];
    }
    const char &at(size_t i) const
    {
        if (i >= n_)
            throw out_of_range("string::at");
        return p_[i];
    }

    iterator begin() { return p_; }
    iterator end() { return p_ + n_; }
    const_iterator begin() const { return p_; }
    const_iterator end() const { return p_ + n_; }

    friend string operator+(const string &a, const string &b)
    {
        string r(a);
        r.append(b);
        return r;
    }

    friend string operator+(const string &a, const char *b)
    {
        string r(a);
        r.append(b);
        return r;
    }

    friend bool operator==(const string &a, const string &b) { return a.compare(b) == 0; }
    friend bool operator!=(const string &a, const string &b) { return a.compare(b) != 0; }
    friend bool operator<(const string &a, const string &b) { return a.compare(b) < 0; }

private:
    char *p_;
    size_t n_;
    size_t cap_;
};

/* ---- optional<T> ------------------------------------------------------ */

template <typename T>
class optional {
public:
    optional() : has_(false), v_() {}
    optional(const T &v) : has_(true), v_(v) {}
    optional(T &&v) : has_(true), v_(static_cast<T &&>(v)) {}

    bool has_value() const { return has_; }
    explicit operator bool() const { return has_; }

    T &value()
    {
        if (!has_)
            throw logic_error("optional has no value");
        return v_;
    }
    const T &value() const
    {
        if (!has_)
            throw logic_error("optional has no value");
        return v_;
    }

    T value_or(const T &fallback) const { return has_ ? v_ : fallback; }
    T &operator*() { return v_; }
    const T &operator*() const { return v_; }
    T *operator->() { return &v_; }
    const T *operator->() const { return &v_; }

    void reset() { has_ = false; }
    void set(const T &v)
    {
        v_ = v;
        has_ = true;
    }

private:
    bool has_;
    T v_;
};

/* ---- unique_ptr<T> ---------------------------------------------------- */

template <typename T>
class unique_ptr {
public:
    unique_ptr() : p_(nullptr) {}
    explicit unique_ptr(T *p) : p_(p) {}
    unique_ptr(const unique_ptr &) = delete;
    unique_ptr &operator=(const unique_ptr &) = delete;

    unique_ptr(unique_ptr &&other) noexcept : p_(other.p_) { other.p_ = nullptr; }
    unique_ptr &operator=(unique_ptr &&other) noexcept
    {
        if (this != &other) {
            delete p_;
            p_ = other.p_;
            other.p_ = nullptr;
        }
        return *this;
    }

    ~unique_ptr() { delete p_; }

    T *get() const { return p_; }
    T *operator->() const { return p_; }
    T &operator*() const { return *p_; }
    explicit operator bool() const { return p_ != nullptr; }

    T *release()
    {
        T *t = p_;
        p_ = nullptr;
        return t;
    }

    void reset(T *p = nullptr)
    {
        if (p_ != p) {
            delete p_;
            p_ = p;
        }
    }

private:
    T *p_;
};

template <typename T, typename... Args>
unique_ptr<T> make_unique(Args &&...args)
{
    return unique_ptr<T>(new T(static_cast<Args &&>(args)...));
}

/* ---- algorithms on iterators ------------------------------------------ */

template <typename T>
const T &min(const T &a, const T &b)
{
    return b < a ? b : a;
}

template <typename T>
const T &max(const T &a, const T &b)
{
    return a < b ? b : a;
}

template <typename T>
const T &clamp(const T &v, const T &lo, const T &hi)
{
    return v < lo ? lo : (hi < v ? hi : v);
}

template <typename It, typename T>
It find(It first, It last, const T &value)
{
    for (; first != last; ++first)
        if (*first == value)
            return first;
    return last;
}

template <typename It, typename T>
size_t count(It first, It last, const T &value)
{
    size_t n = 0;
    for (; first != last; ++first)
        if (*first == value)
            n++;
    return n;
}

template <typename It, typename T>
void fill(It first, It last, const T &value)
{
    for (; first != last; ++first)
        *first = value;
}

template <typename In, typename Out>
Out copy(In first, In last, Out out)
{
    for (; first != last; ++first, ++out)
        *out = *first;
    return out;
}

template <typename It1, typename It2>
bool equal(It1 first, It1 last, It2 other)
{
    for (; first != last; ++first, ++other)
        if (!(*first == *other))
            return false;
    return true;
}

template <typename It>
void sort(It first, It last)
{
    for (It i = first; i != last; ++i) {
        for (It j = i; j != first; --j) {
            It prev = j;
            --prev;
            if (*j < *prev)
                swap(*j, *prev);
            else
                break;
        }
    }
}

} // namespace wcxx

#endif
