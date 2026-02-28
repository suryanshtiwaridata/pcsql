#pragma once

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <vector>

namespace pcsql {

enum class TokenType {
  // keywords
  SELECT,
  FROM,
  WHERE,
  AND,
  OR,
  NOT,
  ORDER,
  BY,
  ASC,
  DESC,
  GROUP,
  HAVING,
  LIMIT,
  OFFSET,
  INSERT,
  INTO,
  VALUES,
  DELETE,
  UPDATE,
  SET,
  AS,
  DISTINCT,
  JOIN,
  LEFT,
  RIGHT,
  INNER,
  ON,
  IN,
  BETWEEN,
  LIKE,
  IS,
  NULL_KW,
  CREATE,
  TABLE,
  DROP,

  // aggregates / functions
  COUNT,
  SUM,
  AVG,
  MIN,
  MAX,

  // literals & identifiers
  IDENTIFIER,
  STRING_LITERAL,
  NUMBER_LITERAL,

  // operators
  STAR,
  COMMA,
  DOT,
  LPAREN,
  RPAREN,
  EQ,
  NEQ,
  LT,
  GT,
  LTE,
  GTE,

  // misc
  SEMICOLON,
  END_OF_INPUT
};

struct Token {
  TokenType type;
  std::string value;
  size_t pos; // position in source

  Token() : type(TokenType::END_OF_INPUT), pos(0) {}
  Token(TokenType t, const std::string &v, size_t p)
      : type(t), value(v), pos(p) {}
};

class Tokenizer {
public:
  static std::vector<Token> tokenize(const std::string &sql) {
    std::vector<Token> tokens;
    size_t i = 0;
    size_t len = sql.size();

    while (i < len) {
      // skip whitespace
      if (std::isspace(static_cast<unsigned char>(sql[i]))) {
        ++i;
        continue;
      }

      size_t start = i;

      // ── single-char tokens ──────────────────────────────────────
      switch (sql[i]) {
      case '*':
        tokens.emplace_back(TokenType::STAR, "*", start);
        ++i;
        continue;
      case ',':
        tokens.emplace_back(TokenType::COMMA, ",", start);
        ++i;
        continue;
      case '.':
        tokens.emplace_back(TokenType::DOT, ".", start);
        ++i;
        continue;
      case '(':
        tokens.emplace_back(TokenType::LPAREN, "(", start);
        ++i;
        continue;
      case ')':
        tokens.emplace_back(TokenType::RPAREN, ")", start);
        ++i;
        continue;
      case ';':
        tokens.emplace_back(TokenType::SEMICOLON, ";", start);
        ++i;
        continue;
      case '=':
        tokens.emplace_back(TokenType::EQ, "=", start);
        ++i;
        continue;
      default:
        break;
      }

      // ── two-char operators ──────────────────────────────────────
      if (sql[i] == '!' && i + 1 < len && sql[i + 1] == '=') {
        tokens.emplace_back(TokenType::NEQ, "!=", start);
        i += 2;
        continue;
      }
      if (sql[i] == '<' && i + 1 < len && sql[i + 1] == '>') {
        tokens.emplace_back(TokenType::NEQ, "<>", start);
        i += 2;
        continue;
      }
      if (sql[i] == '<' && i + 1 < len && sql[i + 1] == '=') {
        tokens.emplace_back(TokenType::LTE, "<=", start);
        i += 2;
        continue;
      }
      if (sql[i] == '>' && i + 1 < len && sql[i + 1] == '=') {
        tokens.emplace_back(TokenType::GTE, ">=", start);
        i += 2;
        continue;
      }
      if (sql[i] == '<') {
        tokens.emplace_back(TokenType::LT, "<", start);
        ++i;
        continue;
      }
      if (sql[i] == '>') {
        tokens.emplace_back(TokenType::GT, ">", start);
        ++i;
        continue;
      }

      // ── string literal ──────────────────────────────────────────
      if (sql[i] == '\'' || sql[i] == '"') {
        char quote = sql[i];
        ++i;
        std::string val;
        while (i < len && sql[i] != quote) {
          if (sql[i] == '\\' && i + 1 < len) {
            val += sql[++i];
          } else {
            val += sql[i];
          }
          ++i;
        }
        if (i >= len)
          throw std::runtime_error("Unterminated string literal");
        ++i; // skip closing quote
        tokens.emplace_back(TokenType::STRING_LITERAL, val, start);
        continue;
      }

      // ── number literal ──────────────────────────────────────────
      if (std::isdigit(static_cast<unsigned char>(sql[i])) ||
          (sql[i] == '-' && i + 1 < len &&
           std::isdigit(static_cast<unsigned char>(sql[i + 1])))) {
        std::string num;
        if (sql[i] == '-') {
          num += '-';
          ++i;
        }
        while (i < len && (std::isdigit(static_cast<unsigned char>(sql[i])) ||
                           sql[i] == '.'))
          num += sql[i++];
        tokens.emplace_back(TokenType::NUMBER_LITERAL, num, start);
        continue;
      }

      // ── identifiers / keywords ──────────────────────────────────
      if (std::isalpha(static_cast<unsigned char>(sql[i])) || sql[i] == '_') {
        std::string word;
        while (i < len && (std::isalnum(static_cast<unsigned char>(sql[i])) ||
                           sql[i] == '_' || sql[i] == ':'))
          word += sql[i++];

        std::string upper = toUpper(word);
        TokenType tt = lookupKeyword(upper);
        tokens.emplace_back(tt, word, start);
        continue;
      }

      throw std::runtime_error(std::string("Unexpected character: ") + sql[i]);
    }

    tokens.emplace_back(TokenType::END_OF_INPUT, "", sql.size());
    return tokens;
  }

private:
  static std::string toUpper(const std::string &s) {
    std::string r = s;
    std::transform(r.begin(), r.end(), r.begin(), ::toupper);
    return r;
  }

  static TokenType lookupKeyword(const std::string &upper) {
    if (upper == "SELECT")
      return TokenType::SELECT;
    if (upper == "FROM")
      return TokenType::FROM;
    if (upper == "WHERE")
      return TokenType::WHERE;
    if (upper == "AND")
      return TokenType::AND;
    if (upper == "OR")
      return TokenType::OR;
    if (upper == "NOT")
      return TokenType::NOT;
    if (upper == "ORDER")
      return TokenType::ORDER;
    if (upper == "BY")
      return TokenType::BY;
    if (upper == "ASC")
      return TokenType::ASC;
    if (upper == "DESC")
      return TokenType::DESC;
    if (upper == "GROUP")
      return TokenType::GROUP;
    if (upper == "HAVING")
      return TokenType::HAVING;
    if (upper == "LIMIT")
      return TokenType::LIMIT;
    if (upper == "OFFSET")
      return TokenType::OFFSET;
    if (upper == "INSERT")
      return TokenType::INSERT;
    if (upper == "INTO")
      return TokenType::INTO;
    if (upper == "VALUES")
      return TokenType::VALUES;
    if (upper == "DELETE")
      return TokenType::DELETE;
    if (upper == "UPDATE")
      return TokenType::UPDATE;
    if (upper == "SET")
      return TokenType::SET;
    if (upper == "AS")
      return TokenType::AS;
    if (upper == "DISTINCT")
      return TokenType::DISTINCT;
    if (upper == "JOIN")
      return TokenType::JOIN;
    if (upper == "LEFT")
      return TokenType::LEFT;
    if (upper == "RIGHT")
      return TokenType::RIGHT;
    if (upper == "INNER")
      return TokenType::INNER;
    if (upper == "ON")
      return TokenType::ON;
    if (upper == "IN")
      return TokenType::IN;
    if (upper == "BETWEEN")
      return TokenType::BETWEEN;
    if (upper == "LIKE")
      return TokenType::LIKE;
    if (upper == "IS")
      return TokenType::IS;
    if (upper == "NULL")
      return TokenType::NULL_KW;
    if (upper == "CREATE")
      return TokenType::CREATE;
    if (upper == "TABLE")
      return TokenType::TABLE;
    if (upper == "DROP")
      return TokenType::DROP;
    if (upper == "COUNT")
      return TokenType::COUNT;
    if (upper == "SUM")
      return TokenType::SUM;
    if (upper == "AVG")
      return TokenType::AVG;
    if (upper == "MIN")
      return TokenType::MIN;
    if (upper == "MAX")
      return TokenType::MAX;
    return TokenType::IDENTIFIER;
  }
};

} // namespace pcsql
