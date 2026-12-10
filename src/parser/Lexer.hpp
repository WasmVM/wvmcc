// Lexer: adapter between streaming Preprocessor and parser Token stream
#pragma once

#include "../pp/Preprocessor.hpp"
#include "Token.hpp"
#include "AST.hpp"
#include <deque>
#include <optional>

namespace wvmcc::parser {

// Lexer emits parser `Token`s from the streaming `Preprocessor`.

class Lexer {
public:
    explicit Lexer(wvmcc::Preprocessor& ps);

    // Peek next parser Token (skips whitespace/newline)
    std::optional<Token> peek();

    // Consume and return next Token
    std::optional<Token> next();

    // Monotonic count of tokens consumed via next(). A reliable progress
    // measure for parser loops (source offsets are not unique across macro
    // expansion / includes, so they cannot be used to detect a stalled loop).
    std::size_t consumed() const { return consumed_; }

    // Skip contiguous whitespace and newline tokens
    void skipWhitespaceAndNewlines();





    // Undo one next(): the token is returned again by the following
    // peek()/next(). Used for two-token lookahead (`ident :` labeled-statement
    // detection), where the identifier must be re-parsed as an expression when
    // no ':' follows. LIFO when called repeatedly.
    void pushBack(const Token& t) { pending_.push_front(t); }

    // #203: where the input ended, for a diagnostic such as "expected '}'"
    // at end of file. As host cc reports it: on the final newline when the
    // input ends with one, otherwise just past the last character. Empty when
    // nothing has been read.
    std::optional<wvmcc::SourcePos> endOfInput() const;

private:
    wvmcc::Preprocessor* pp{nullptr};
    std::optional<wvmcc::PPToken> la;
    std::deque<Token> pending_;   // pushed-back tokens, served before `pp`
    std::size_t consumed_{0};
    // #203: span of the last preprocessing token read from `pp`, of any kind
    // (whitespace and newlines included), and whether it was a newline.
    std::optional<wvmcc::SourceSpan> lastSpan_;
    bool lastWasNewline_{false};
    void noteRead(const wvmcc::PPToken& t);

    void refillLA();
};

} // namespace wvmcc::parser
