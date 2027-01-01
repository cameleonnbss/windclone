/* Host test for the C++ STL subset (src/user/cxx/stl.hpp) and its exception
 * hierarchy (src/user/cxx/exception.hpp).
 *
 * Runs with ordinary g++ on the build machine; the same headers compile
 * freestanding into /bin/cxxstl with the runtime in runtime.cpp. Covers
 * templates (vector<T>, optional<T>, pair<A,B>, unique_ptr<T>, make_unique,
 * generic algorithms), iterators (raw-pointer begin/end) and real C++
 * exceptions (throw/catch by derived class, by base class, catch(...),
 * rethrow, destructor running while the stack unwinds).
 *
 * SPDX-License-Identifier: MIT
 */
#include <cstdio>
#include <cstring>

#include "../../src/user/cxx/stl.hpp"

static int failures;

static void check(bool cond, const char *what)
{
    if (!cond) {
        std::printf("FAIL %s\n", what);
        failures++;
    } else {
        std::printf("ok   %s\n", what);
    }
}

struct Tracker {
    static int alive;
    int id;
    Tracker() : id(0) { alive++; }
    explicit Tracker(int v) : id(v) { alive++; }
    Tracker(const Tracker &o) : id(o.id) { alive++; }
    Tracker(Tracker &&o) noexcept : id(o.id)
    {
        o.id = -1;
        alive++;
    }
    Tracker &operator=(const Tracker &o)
    {
        id = o.id;
        return *this;
    }
    Tracker &operator=(Tracker &&o) noexcept
    {
        id = o.id;
        o.id = -1;
        return *this;
    }
    ~Tracker() { alive--; }
    bool operator<(const Tracker &o) const { return id < o.id; }
    bool operator==(const Tracker &o) const { return id == o.id; }
};
int Tracker::alive = 0;

struct Unwinder {
    static int dtors;
    ~Unwinder() { dtors++; }
};
int Unwinder::dtors = 0;

int main()
{
    using namespace wcxx;

    /* vector<int>: growth, iterators, algorithms, move. */
    vector<int> v;
    for (int i = 0; i < 10; i++)
        v.push_back(10 - i);
    check(v.size() == 10 && !v.empty(), "vector push_back size");
    sort(v.begin(), v.end());
    bool sorted = true;
    for (size_t i = 1; i < v.size(); i++)
        if (v[i - 1] > v[i])
            sorted = false;
    check(sorted && v.front() == 1 && v.back() == 10, "vector sort + front/back");
    check(count(v.begin(), v.end(), 5) == 1, "algorithm count");
    check(find(v.begin(), v.end(), 7) - v.begin() == 6, "algorithm find");
    int tmp[10];
    copy(v.begin(), v.end(), tmp);
    check(equal(v.begin(), v.end(), tmp), "algorithm copy + equal");
    fill(tmp, tmp + 10, 42);
    check(tmp[0] == 42 && tmp[9] == 42, "algorithm fill");
    v.pop_back();
    check(v.size() == 9 && v.back() == 9, "vector pop_back");
    vector<int> moved = move(v);
    check(moved.size() == 9 && v.empty(), "vector move constructor");
    vector<int> init = {3, 1, 2};
    sort(init.begin(), init.end());
    check(init[0] == 1 && init[2] == 3, "vector initializer_list + sort");

    /* Loops over a template container destroy cleanly. */
    {
        vector<Tracker> tv;
        tv.push_back(Tracker(3));
        tv.push_back(Tracker(1));
        tv.push_back(Tracker(2));
        sort(tv.begin(), tv.end());
        check(tv[0].id == 1 && tv[2].id == 3, "vector<Tracker> template sort");
    }
    check(Tracker::alive == 0, "vector<Tracker> destructors");

    /* string: append, find, substr, compare, operator+. */
    string s("Wind");
    s += "Clone";
    s.push_back('!');
    check(s == "WindClone!" && s.size() == 10, "string append");
    check(s.find("Clone") == 4 && s.find("zzz") == string::npos, "string find");
    check(s.substr(4, 5) == "Clone", "string substr");
    string t = s.substr(0, 4) + "-" + string::from_long(869);
    check(t == "Wind-869", "string operator+ and from_long");
    check(t.compare("Wind-869") == 0 && !(t < "Wind-868"), "string compare");

    /* optional, pair, unique_ptr, clamp. */
    optional<int> empty;
    check(!empty.has_value() && empty.value_or(7) == 7, "optional empty");
    optional<int> some(42);
    check(some.has_value() && some.value() == 42 && *some == 42, "optional value");
    pair<string, int> p = make_pair(string("clé"), 3);
    check(p.first == "clé" && p.second == 3, "pair template");
    unique_ptr<Tracker> up = make_unique<Tracker>(99);
    check(up && up->id == 99, "make_unique + unique_ptr");
    check(clamp(15, 1, 10) == 10 && min(3, 8) == 3 && max(3, 8) == 8, "min/max/clamp");
    array<int, 3> a = {{4, 5, 6}};
    check(a.size() == 3 && a.at(1) == 5, "array template");

    /* Exceptions: at() on vector/string throws out_of_range. */
    bool caught = false;
    try {
        (void)v.at(100);
    } catch (const out_of_range &e) {
        caught = std::strcmp(e.what(), "vector::at") == 0;
    }
    check(caught, "vector::at throws out_of_range");
    caught = false;
    try {
        (void)s.at(100);
    } catch (const logic_error &e) {
        caught = std::strcmp(e.what(), "string::at") == 0;
    }
    check(caught, "string::at caught as logic_error");
    caught = false;
    try {
        (void)empty.value();
    } catch (const exception &e) {
        caught = std::strcmp(e.what(), "optional has no value") == 0;
    }
    check(caught, "optional::value throws caught as exception");

    /* catch(...), rethrow, and unwinding destructors. */
    caught = false;
    try {
        throw runtime_error("boom");
    } catch (...) {
        caught = true;
    }
    check(caught, "catch (...)");
    Unwinder::dtors = 0;
    caught = false;
    try {
        Unwinder u;
        throw out_of_range("unwind");
    } catch (const exception &) {
        caught = true;
    }
    check(caught && Unwinder::dtors == 1, "destructor runs during unwind");
    caught = false;
    try {
        try {
            throw out_of_range("again");
        } catch (const logic_error &) {
            throw;
        }
    } catch (const exception &e) {
        caught = std::strcmp(e.what(), "again") == 0;
    }
    check(caught, "rethrow preserves the exception");

    if (failures != 0) {
        std::printf("CXX STL TEST FAILED (%d)\n", failures);
        return 1;
    }
    std::printf("CXX STL TEST OK\n");
    return 0;
}
