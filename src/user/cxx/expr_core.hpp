/* WindClone — C++ expression core shared by /bin/expr and its host tests.
 *
 * This is the first C++ component in WindClone userland. It is deliberately
 * written the way C++ is strong: an abstract Node hierarchy with virtual
 * eval(), an owning UniquePtr<T> for RAII, a small Lexer/Parser pair, and real
 * exceptions (ExprError thrown on syntax errors and at evaluation time for a
 * division by zero) caught by the caller.
 *
 * The header only depends on <stddef.h>: no libc, no libstdc++. A hosted test
 * can include it with ordinary g++ and exercise the same code; on WindClone
 * src/user/cxx/runtime.cpp supplies new/delete and the exception ABI.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_CXX_EXPR_CORE_HPP
#define WINDCLONE_CXX_EXPR_CORE_HPP

#include <stddef.h>

namespace wcxx {

/* Thrown by the lexer/parser on bad input and by BinaryNode at eval time when
 * the divisor is zero. Caught by const reference at the top of /bin/expr. */
class ExprError {
public:
    enum Kind { Syntax, BadChar, DivZero, Overflow };

    ExprError(Kind k, size_t at = 0) : kind_(k), pos_(at) {}

    Kind kind() const { return kind_; }
    size_t pos() const { return pos_; }

private:
    Kind kind_;
    size_t pos_;
};

/* Minimal unique-ownership pointer. std::unique_ptr is not available here;
 * the move-only semantics and the destructor that calls delete are what make
 * parse trees leak-free when an exception unwinds through the parser. */
template <typename T>
class UniquePtr {
public:
    UniquePtr() : p_(nullptr) {}
    explicit UniquePtr(T *p) : p_(p) {}
    UniquePtr(const UniquePtr &) = delete;
    UniquePtr &operator=(const UniquePtr &) = delete;
    UniquePtr(UniquePtr &&other) noexcept : p_(other.p_) { other.p_ = nullptr; }
    UniquePtr &operator=(UniquePtr &&other) noexcept
    {
        if (this != &other) {
            delete p_;
            p_ = other.p_;
            other.p_ = nullptr;
        }
        return *this;
    }
    ~UniquePtr() { delete p_; }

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

enum class TokenKind {
    Number,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    LParen,
    RParen,
    End
};

struct Token {
    TokenKind kind;
    long long value;
    size_t pos;
};

class Lexer {
public:
    Lexer(const char *text, size_t len) : s_(text), len_(len), pos_(0) {}

    Token next()
    {
        while (pos_ < len_ && s_[pos_] == ' ')
            pos_++;
        if (pos_ >= len_)
            return Token{TokenKind::End, 0, pos_};
        const size_t start = pos_;
        const char c = s_[pos_];
        switch (c) {
        case '+': pos_++; return Token{TokenKind::Plus, 0, start};
        case '-': pos_++; return Token{TokenKind::Minus, 0, start};
        case '*': pos_++; return Token{TokenKind::Star, 0, start};
        case '/': pos_++; return Token{TokenKind::Slash, 0, start};
        case '%': pos_++; return Token{TokenKind::Percent, 0, start};
        case '(': pos_++; return Token{TokenKind::LParen, 0, start};
        case ')': pos_++; return Token{TokenKind::RParen, 0, start};
        default: break;
        }
        if (c < '0' || c > '9')
            throw ExprError(ExprError::BadChar, start);
        unsigned long long v = 0;
        while (pos_ < len_ && s_[pos_] >= '0' && s_[pos_] <= '9') {
            const unsigned d = static_cast<unsigned>(s_[pos_] - '0');
            if (v > (static_cast<unsigned long long>(__LONG_LONG_MAX__) - d) / 10ULL)
                throw ExprError(ExprError::Overflow, start);
            v = v * 10ULL + d;
            pos_++;
        }
        return Token{TokenKind::Number, static_cast<long long>(v), start};
    }

private:
    const char *s_;
    size_t len_;
    size_t pos_;
};

class Node {
public:
    virtual ~Node() {}
    virtual long long eval() const = 0;
};

class NumberNode : public Node {
public:
    explicit NumberNode(long long v) : value_(v) {}
    long long eval() const override { return value_; }

private:
    long long value_;
};

class UnaryNode : public Node {
public:
    UnaryNode(char op, UniquePtr<Node> operand)
        : op_(op), operand_(operand.release())
    {
    }
    long long eval() const override
    {
        const long long v = operand_->eval();
        return op_ == '-' ? -v : v;
    }

private:
    char op_;
    UniquePtr<Node> operand_;
};

class BinaryNode : public Node {
public:
    BinaryNode(char op, UniquePtr<Node> lhs, UniquePtr<Node> rhs)
        : op_(op), lhs_(lhs.release()), rhs_(rhs.release())
    {
    }
    long long eval() const override
    {
        const long long a = lhs_->eval();
        const long long b = rhs_->eval();
        switch (op_) {
        case '+': return a + b;
        case '-': return a - b;
        case '*': return a * b;
        case '/':
            if (b == 0)
                throw ExprError(ExprError::DivZero);
            return a / b;
        case '%':
            if (b == 0)
                throw ExprError(ExprError::DivZero);
            return a % b;
        default:
            throw ExprError(ExprError::Syntax);
        }
    }

private:
    char op_;
    UniquePtr<Node> lhs_;
    UniquePtr<Node> rhs_;
};

class Parser {
public:
    Parser(const char *text, size_t len) : lex_(text, len), tok_(lex_.next()) {}

    UniquePtr<Node> parse()
    {
        UniquePtr<Node> n = parse_expr();
        if (tok_.kind != TokenKind::End)
            throw ExprError(ExprError::Syntax, tok_.pos);
        return n;
    }

private:
    void advance() { tok_ = lex_.next(); }

    static UniquePtr<Node> moved(UniquePtr<Node> &p)
    {
        return UniquePtr<Node>(p.release());
    }

    UniquePtr<Node> parse_expr()
    {
        UniquePtr<Node> lhs = parse_term();
        while (tok_.kind == TokenKind::Plus || tok_.kind == TokenKind::Minus) {
            const char op = tok_.kind == TokenKind::Plus ? '+' : '-';
            advance();
            UniquePtr<Node> rhs = parse_term();
            UniquePtr<Node> joined(
                new BinaryNode(op, moved(lhs), moved(rhs)));
            lhs = moved(joined);
        }
        return lhs;
    }

    UniquePtr<Node> parse_term()
    {
        UniquePtr<Node> lhs = parse_factor();
        while (tok_.kind == TokenKind::Star || tok_.kind == TokenKind::Slash ||
               tok_.kind == TokenKind::Percent) {
            const char op = tok_.kind == TokenKind::Star ? '*'
                          : tok_.kind == TokenKind::Slash ? '/'
                                                          : '%';
            advance();
            UniquePtr<Node> rhs = parse_factor();
            UniquePtr<Node> joined(
                new BinaryNode(op, moved(lhs), moved(rhs)));
            lhs = moved(joined);
        }
        return lhs;
    }

    UniquePtr<Node> parse_factor()
    {
        if (tok_.kind == TokenKind::Plus || tok_.kind == TokenKind::Minus) {
            const char op = tok_.kind == TokenKind::Plus ? '+' : '-';
            advance();
            UniquePtr<Node> operand = parse_factor();
            return UniquePtr<Node>(new UnaryNode(op, moved(operand)));
        }
        return parse_primary();
    }

    UniquePtr<Node> parse_primary()
    {
        if (tok_.kind == TokenKind::Number) {
            const long long v = tok_.value;
            advance();
            return UniquePtr<Node>(new NumberNode(v));
        }
        if (tok_.kind == TokenKind::LParen) {
            advance();
            UniquePtr<Node> inner = parse_expr();
            if (tok_.kind != TokenKind::RParen)
                throw ExprError(ExprError::Syntax, tok_.pos);
            advance();
            return inner;
        }
        throw ExprError(ExprError::Syntax, tok_.pos);
    }

    Lexer lex_;
    Token tok_;
};

/* Parse and evaluate `text[0..len)`. Throws ExprError on any error. */
inline long long evaluate(const char *text, size_t len)
{
    Parser p(text, len);
    UniquePtr<Node> root = p.parse();
    return root->eval();
}

} // namespace wcxx

#endif
