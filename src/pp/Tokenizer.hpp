#pragma once

#include <cstdint>
#include <string>
#include <optional>
#include <deque>
#include <istream>
#include <unordered_set>
#include <vector>
#include "../common.hpp"

namespace wvmcc {

enum class PPTokenKind {
    HeaderName,
    Identifier,
    PPNumber,
    CharConst,
    StringLiteral,
    Punctuator,
    Whitespace,
    Newline,
    Other
};

// #168: one element of a decoded literal before it is encoded for its prefix.
// `raw` marks an octal/hexadecimal escape, whose value is a code unit of the
// literal's type (6.4.4.4p6-p9); every other element (source character,
// simple escape, UCN) is a code point.
struct LiteralUnit {
    uint32_t value;
    bool raw;
};

// #168: encode decoded literal elements for a literal prefix ("", "u8", "u",
// "U", "L"), as little-endian code units. Unprefixed and u8 literals are UTF-8
// (a raw escape is one byte); u is UTF-16 (a code point above U+FFFF becomes a
// surrogate pair); U and L are UTF-32 (wchar_t is a 32-bit int). The element
// size in bytes is stored in `elemSize`, the number of code units in `units`.
inline std::string encodeLiteralUnits(const std::vector<LiteralUnit>& in,
                                      const std::string& prefix,
                                      size_t& elemSize, size_t& units) {
    std::string out;
    units = 0;
    auto put = [&](uint32_t v, size_t n) {
        for (size_t i = 0; i < n; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
        ++units;
    };
    if (prefix == "u") {
        elemSize = 2;
        for (const auto& u : in) {
            if (!u.raw && u.value > 0xFFFF) {
                uint32_t c = u.value - 0x10000;
                put(0xD800 | (c >> 10), 2);
                put(0xDC00 | (c & 0x3FF), 2);
            } else {
                put(u.value & 0xFFFF, 2);
            }
        }
    } else if (prefix == "U" || prefix == "L") {
        elemSize = 4;
        for (const auto& u : in) put(u.value, 4);
    } else {
        elemSize = 1;
        for (const auto& u : in) {
            uint32_t cp = u.value;
            if (u.raw || cp <= 0x7F) { put(cp & 0xFF, 1); continue; }
            if (cp <= 0x7FF) {
                put(0xC0 | ((cp >> 6) & 0x1F), 1);
                put(0x80 | (cp & 0x3F), 1);
            } else if (cp <= 0xFFFF) {
                put(0xE0 | ((cp >> 12) & 0x0F), 1);
                put(0x80 | ((cp >> 6) & 0x3F), 1);
                put(0x80 | (cp & 0x3F), 1);
            } else {
                put(0xF0 | ((cp >> 18) & 0x07), 1);
                put(0x80 | ((cp >> 12) & 0x3F), 1);
                put(0x80 | ((cp >> 6) & 0x3F), 1);
                put(0x80 | (cp & 0x3F), 1);
            }
        }
    }
    return out;
}

// #168: decode UTF-8 bytes into code points (one per byte when malformed);
// used for literals that carry no decoded elements (e.g. stringification).
inline std::vector<LiteralUnit> literalUnitsFromUtf8(const std::string& s) {
    std::vector<LiteralUnit> out;
    for (size_t p = 0; p < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[p]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        bool ok = n > 0 && p + n <= s.size();
        for (size_t k = 1; ok && k < n; ++k)
            if ((static_cast<unsigned char>(s[p + k]) & 0xC0) != 0x80) ok = false;
        if (!ok) { out.push_back({c, false}); ++p; continue; }
        uint32_t cp = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
        for (size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[p + k]) & 0x3F);
        out.push_back({cp, false});
        p += n;
    }
    return out;
}

struct PPToken {
    PPTokenKind kind;
    SourceSpan span;
    std::string lexeme;
    std::unordered_set<std::string> paintedMacros;  // Paint semantics: macros that have tried to expand this token
    
    // Check if this token is painted with a given macro name
    bool isPainted(const std::string& macroName) const {
        return paintedMacros.count(macroName) > 0;
    }
    
    // Mark this token as painted with a macro name
    void paint(const std::string& macroName) {
        paintedMacros.insert(macroName);
    }
    
    // Copy paint set from another token
    void copyPaint(const PPToken& other) {
        for (const auto& m : other.paintedMacros) {
            paintedMacros.insert(m);
        }
    }
    // Decoded metadata filled by the preprocessor Phase-5 normalization.
    // For character constants this holds the numeric value after decoding
    // escape sequences and UCNs. For string literals this holds the inner
    // decoded bytes (not including surrounding quotes or prefix).
    std::optional<uint32_t> decodedCharValue;
    std::optional<std::string> decodedString;
    // #168: the decoded elements of a string literal, kept so the lexer can
    // encode them for the prefix that results from phase-6 concatenation.
    std::optional<std::vector<LiteralUnit>> decodedUnits;
};

class SourceBuffer {
public:
    explicit SourceBuffer(std::istream& in);
    bool next_char(char& outCh, SourcePos& outPos);
    // Physical source position of the next unconsumed character. Output
    // characters carry the raw position they were produced from, so positions
    // stay correct across collapsed constructs (block comments, line splices,
    // trigraphs) that emit fewer characters than they consume.
    SourcePos position() const { return ring.empty() ? pos : ring.front().second; }
    void reset();
    
    // Ring-buffer based lookahead API
    // Ensure at least k characters available in lookahead buffer
    void ensure(std::size_t k);
    // Peek i-th lookahead character (0-based), std::nullopt if EOF before i
    std::optional<char> peek(std::size_t i);
    // Consume n characters from lookahead (returns true if fully consumed)
    bool consume(std::size_t n);
    // Get and consume one character from lookahead
    std::optional<char> get();

private:
    enum class State { Normal, InString, InChar, InBlockComment, InLineComment };
    std::istream& inStream;
    std::string inputAccum; // normalized input accumulated incrementally from inStream
    bool eof{false};
    State st{State::Normal};
    bool esc{false};
    std::size_t rawIdx{0};
    bool lastOutputWasWhitespace{false};
    std::deque<std::pair<char, SourcePos>> charBuf;
    std::deque<std::pair<char, SourcePos>> ring;
    bool pendingSpace{false};
    SourcePos pos{0,1,1,0};    // position just past the last consumed character
    SourcePos rawPos{0,1,1,0}; // physical position of inputAccum[rawIdx]

    char trigraph_at(std::size_t idx) const;
    void fill_buffer();
    void ensure_input(std::size_t upto);
    void account_consumed(char ch, const SourcePos& at);
    void advance_raw(std::size_t n);
    
    // Helper methods for fill_buffer complexity reduction
    bool handlePendingSpace();
    bool handleCarriageReturn();
    bool processNormalState(char c);
    bool tryProcessComment(char c);
    bool tryProcessLineSplicing(char c);
    bool processStringState(char c);
    bool processCharState(char c);
    bool processBlockCommentState(char c);
    bool processLineCommentState(char c);
};

class Tokenizer {
public:
    explicit Tokenizer(std::istream& in);
    
    // Streaming API: read next token; returns std::nullopt at EOF
    std::optional<PPToken> next();
    // Lookahead: peek next token without consuming; std::nullopt at EOF
    std::optional<PPToken> peek();
    // Reset tokenizer state to the beginning of input
    void reset();
    
    // Optional convenience: check if we've reached end-of-input
    bool empty() {
        return !feeder.peek(0).has_value();
    }

    // Range-style iteration support (consuming iterator)
    class Iterator {
    public:
        using iterator_category = std::input_iterator_tag;
        using value_type = PPToken;
        using difference_type = std::ptrdiff_t;
        using pointer = const PPToken*;
        using reference = const PPToken&;

        Iterator() = default;
        explicit Iterator(Tokenizer* tz) : tz(tz) {
            advance();
        }

        reference operator*() const { return *current; }
        pointer operator->() const { return &(*current); }

        Iterator& operator++() { advance(); return *this; }
        Iterator operator++(int) { Iterator tmp = *this; advance(); return tmp; }

        bool operator==(const Iterator& other) const {
            if (eof && other.eof) return true;
            return tz == other.tz && eof == other.eof;
        }
        bool operator!=(const Iterator& other) const { return !(*this == other); }

    private:
        void advance();
        Tokenizer* tz{nullptr};
        bool eof{true};
        std::optional<PPToken> current;
    };

    Iterator begin();
    Iterator end();

private:
    static bool is_digit(char c);
    static bool is_nondigit(char c);
    static bool is_space(char c);
    static bool is_hex(char c);
    static bool is_oct(char c);

    // Member state for tokenization
    SourceBuffer feeder;
    std::optional<PPToken> lookahead;

    // no-op: emit helper removed in feeder-only design
    bool try_ucn(size_t idx, size_t& consumed);
    bool starts_char(size_t idx, size_t& prefixLen);
    bool starts_string(size_t idx, size_t& prefixLen);

    // Core worker to produce one token; returns false at EOF
    bool readNextToken(PPToken& out);
    
    // Helper methods for readNextToken - each handles one token type
    bool tryReadPPNumber(PPToken& out, char c, const SourcePos& begin);
    bool tryReadCharConstant(PPToken& out, const SourcePos& begin);
    bool tryReadStringLiteral(PPToken& out, const SourcePos& begin);
    bool tryReadNewline(PPToken& out, char c, const SourcePos& begin);
    bool tryReadWhitespace(PPToken& out, char c, const SourcePos& begin);
    bool tryReadIdentifier(PPToken& out, char c, const SourcePos& begin);
    bool tryReadPunctuator(PPToken& out, const SourcePos& begin);
    void readOtherToken(PPToken& out, const SourcePos& begin);
    
    // Helper methods for tryReadCharConstant - escape sequence processing
    bool processEscapeHex(std::string& lex, bool& escaped);
    bool processEscapeUnicode(std::string& lex, bool& escaped, int count);
    bool processEscapeOctal(std::string& lex, bool& escaped);
    bool processEscapedChar(char d, std::string& lex, bool& escaped);
    
    // Helper methods for tryReadPPNumber
    bool tryConsumeInitialDot(std::string& lex);
    bool tryConsumeInitialDigit(std::string& lex);
    bool processExponentNotation(char d, std::string& lex);
    void consumeDigitsAfterExponent(std::string& lex);
    
    // Helper methods for tryReadIdentifier
    bool canStartIdentifier(char c);
    bool tryConsumeIdentifierStart(char c, std::string& lex);
    bool consumeUCN(std::string& lex);
    void consumeIdentifierContinuation(std::string& lex);
    
    // Helper methods for tryReadStringLiteral
    void consumeStringPrefix(std::string& lex, size_t prefixLen);
    void consumeOpeningQuote(std::string& lex);
    void processStringContent(std::string& lex);
};

} // namespace wvmcc
