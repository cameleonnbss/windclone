/* WindClone — minimal C++ exception hierarchy for freestanding user programs.
 *
 * The unwinder and throw/catch plumbing already live in runtime.cpp (linked
 * from libsupc++/libgcc_eh); this header gives the userland STL a standard
 * shape to throw: exception -> logic_error -> out_of_range, plus bad_alloc
 * and runtime_error. No libstdc++ type is reused.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_CXX_EXCEPTION_HPP
#define WINDCLONE_CXX_EXCEPTION_HPP

namespace wcxx {

class exception {
public:
    virtual ~exception() {}
    virtual const char *what() const noexcept { return "wcxx::exception"; }
};

class logic_error : public exception {
public:
    explicit logic_error(const char *msg = "logic error") : msg_(msg) {}
    const char *what() const noexcept override { return msg_; }

private:
    const char *msg_;
};

class out_of_range : public logic_error {
public:
    explicit out_of_range(const char *msg = "out of range") : logic_error(msg) {}
};

class bad_alloc : public exception {
public:
    const char *what() const noexcept override { return "bad_alloc"; }
};

class runtime_error : public logic_error {
public:
    explicit runtime_error(const char *msg = "runtime error") : logic_error(msg) {}
};

} // namespace wcxx

#endif
