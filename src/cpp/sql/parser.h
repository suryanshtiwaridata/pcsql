#pragma once

#include "tokenizer.h"
#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace pcsql {

// ─── AST Node Types ─────────────────────────────────────────────────────────

enum class AggFunc { NONE, COUNT, SUM, AVG, MIN, MAX };

struct SelectColumn {
  std::string name;  // column name or "*"
  std::string alias; // optional AS alias
  AggFunc agg = AggFunc::NONE;
  bool isStar = false;
};

enum class CondOp { EQ, NEQ, LT, GT, LTE, GTE, LIKE };

struct Condition {
  std::string column;
  CondOp op;
  std::string value; // literal value to compare against
  bool isStringVal;  // was the value a string literal?
};

enum class LogicOp { AND, OR };

struct WhereClause {
  std::vector<Condition> conditions;
  std::vector<LogicOp> logicOps; // conditions[0] logicOps[0] conditions[1] ...
};

struct OrderByClause {
  std::string column;
  bool ascending = true;
};

struct InsertStatement {
  std::string tableName;
  std::vector<std::string> columns; // optional column list
  std::vector<std::vector<std::string>> rows;
};

struct DeleteStatement {
  std::string tableName;
  WhereClause where;
  bool hasWhere = false;
};

struct SelectStatement {
  std::vector<SelectColumn> columns;
  std::string tableName;
  WhereClause where;
  bool hasWhere = false;
  std::vector<std::string> groupBy;
  std::vector<OrderByClause> orderBy;
  int limit = -1;
  bool distinct = false;
};

enum class StatementType { SELECT, INSERT, DELETE };

struct ParsedStatement {
  StatementType type;
  SelectStatement select;
  InsertStatement insert;
  DeleteStatement del;
};

// ─── Parser ─────────────────────────────────────────────────────────────────

class SQLParser {
public:
  static ParsedStatement parse(const std::string &sql) {
    auto tokens = Tokenizer::tokenize(sql);
    SQLParser parser(tokens);
    return parser.parseStatement();
  }

private:
  std::vector<Token> tokens_;
  size_t pos_ = 0;

  explicit SQLParser(const std::vector<Token> &tokens) : tokens_(tokens) {}

  // ── helpers ─────────────────────────────────────────────────────────
  const Token &current() const { return tokens_[pos_]; }

  const Token &peek(size_t ahead = 0) const {
    size_t idx = pos_ + ahead;
    return idx < tokens_.size() ? tokens_[idx] : tokens_.back();
  }

  Token advance() { return tokens_[pos_++]; }

  Token expect(TokenType t) {
    if (current().type != t)
      throw std::runtime_error("Expected " + tokenTypeName(t) + " but got '" +
                               current().value + "'");
    return advance();
  }

  bool match(TokenType t) {
    if (current().type == t) {
      advance();
      return true;
    }
    return false;
  }

  bool check(TokenType t) const { return current().type == t; }

  std::string toUpper(const std::string &s) const {
    std::string r = s;
    std::transform(r.begin(), r.end(), r.begin(), ::toupper);
    return r;
  }

  // ── statement dispatch ──────────────────────────────────────────────
  ParsedStatement parseStatement() {
    ParsedStatement stmt;

    if (check(TokenType::SELECT)) {
      stmt.type = StatementType::SELECT;
      stmt.select = parseSelect();
    } else if (check(TokenType::INSERT)) {
      stmt.type = StatementType::INSERT;
      stmt.insert = parseInsert();
    } else if (check(TokenType::DELETE)) {
      stmt.type = StatementType::DELETE;
      stmt.del = parseDelete();
    } else {
      throw std::runtime_error("Unsupported statement: " + current().value);
    }

    match(TokenType::SEMICOLON); // optional trailing semicolon
    return stmt;
  }

  // ── SELECT ──────────────────────────────────────────────────────────
  SelectStatement parseSelect() {
    SelectStatement sel;
    expect(TokenType::SELECT);

    // DISTINCT?
    if (match(TokenType::DISTINCT))
      sel.distinct = true;

    // columns
    sel.columns = parseSelectColumns();

    // FROM
    expect(TokenType::FROM);
    sel.tableName = expect(TokenType::IDENTIFIER).value;

    // WHERE?
    if (match(TokenType::WHERE)) {
      sel.where = parseWhere();
      sel.hasWhere = true;
    }

    // GROUP BY?
    if (check(TokenType::GROUP)) {
      advance(); // GROUP
      expect(TokenType::BY);
      do {
        sel.groupBy.push_back(expect(TokenType::IDENTIFIER).value);
      } while (match(TokenType::COMMA));
    }

    // ORDER BY?
    if (check(TokenType::ORDER)) {
      advance(); // ORDER
      expect(TokenType::BY);
      do {
        OrderByClause ob;
        ob.column = expect(TokenType::IDENTIFIER).value;
        if (match(TokenType::DESC))
          ob.ascending = false;
        else
          match(TokenType::ASC);
        sel.orderBy.push_back(ob);
      } while (match(TokenType::COMMA));
    }

    // LIMIT?
    if (match(TokenType::LIMIT)) {
      sel.limit = std::stoi(expect(TokenType::NUMBER_LITERAL).value);
    }

    return sel;
  }

  std::vector<SelectColumn> parseSelectColumns() {
    std::vector<SelectColumn> cols;
    do {
      SelectColumn sc;

      // aggregate?
      if (isAggFunc(current().type)) {
        sc.agg = toAggFunc(current().type);
        advance();
        expect(TokenType::LPAREN);
        if (match(TokenType::STAR)) {
          sc.name = "*";
          sc.isStar = true;
        } else {
          sc.name = expect(TokenType::IDENTIFIER).value;
        }
        expect(TokenType::RPAREN);
      } else if (match(TokenType::STAR)) {
        sc.name = "*";
        sc.isStar = true;
      } else {
        sc.name = expect(TokenType::IDENTIFIER).value;
      }

      // alias? (accept keywords as aliases too)
      if (match(TokenType::AS)) {
        sc.alias = advance().value;
      }

      cols.push_back(sc);
    } while (match(TokenType::COMMA));

    return cols;
  }

  // ── WHERE ───────────────────────────────────────────────────────────
  WhereClause parseWhere() {
    WhereClause wc;
    wc.conditions.push_back(parseCondition());

    while (check(TokenType::AND) || check(TokenType::OR)) {
      wc.logicOps.push_back(current().type == TokenType::AND ? LogicOp::AND
                                                             : LogicOp::OR);
      advance();
      wc.conditions.push_back(parseCondition());
    }

    return wc;
  }

  Condition parseCondition() {
    Condition cond;
    cond.column = expect(TokenType::IDENTIFIER).value;
    cond.op = parseCondOp();

    if (check(TokenType::STRING_LITERAL)) {
      cond.value = advance().value;
      cond.isStringVal = true;
    } else if (check(TokenType::NUMBER_LITERAL)) {
      cond.value = advance().value;
      cond.isStringVal = false;
    } else {
      // identifier or keyword used as value
      cond.value = advance().value;
      cond.isStringVal = false;
    }

    return cond;
  }

  CondOp parseCondOp() {
    if (match(TokenType::EQ))
      return CondOp::EQ;
    if (match(TokenType::NEQ))
      return CondOp::NEQ;
    if (match(TokenType::LT))
      return CondOp::LT;
    if (match(TokenType::GT))
      return CondOp::GT;
    if (match(TokenType::LTE))
      return CondOp::LTE;
    if (match(TokenType::GTE))
      return CondOp::GTE;
    if (match(TokenType::LIKE))
      return CondOp::LIKE;
    throw std::runtime_error("Expected comparison operator, got: " +
                             current().value);
  }

  // ── INSERT ──────────────────────────────────────────────────────────
  InsertStatement parseInsert() {
    InsertStatement ins;
    expect(TokenType::INSERT);
    expect(TokenType::INTO);
    ins.tableName = expect(TokenType::IDENTIFIER).value;

    // optional column list
    if (match(TokenType::LPAREN)) {
      do {
        ins.columns.push_back(expect(TokenType::IDENTIFIER).value);
      } while (match(TokenType::COMMA));
      expect(TokenType::RPAREN);
    }

    expect(TokenType::VALUES);

    // parse value tuples
    do {
      expect(TokenType::LPAREN);
      std::vector<std::string> row;
      do {
        if (check(TokenType::STRING_LITERAL) ||
            check(TokenType::NUMBER_LITERAL)) {
          row.push_back(advance().value);
        } else if (check(TokenType::NULL_KW)) {
          advance();
          row.push_back("");
        } else {
          row.push_back(advance().value);
        }
      } while (match(TokenType::COMMA));
      expect(TokenType::RPAREN);
      ins.rows.push_back(row);
    } while (match(TokenType::COMMA));

    return ins;
  }

  // ── DELETE ──────────────────────────────────────────────────────────
  DeleteStatement parseDelete() {
    DeleteStatement del;
    expect(TokenType::DELETE);
    expect(TokenType::FROM);
    del.tableName = expect(TokenType::IDENTIFIER).value;

    if (match(TokenType::WHERE)) {
      del.where = parseWhere();
      del.hasWhere = true;
    }

    return del;
  }

  // ── utilities ───────────────────────────────────────────────────────
  static bool isAggFunc(TokenType t) {
    return t == TokenType::COUNT || t == TokenType::SUM ||
           t == TokenType::AVG || t == TokenType::MIN || t == TokenType::MAX;
  }

  static AggFunc toAggFunc(TokenType t) {
    switch (t) {
    case TokenType::COUNT:
      return AggFunc::COUNT;
    case TokenType::SUM:
      return AggFunc::SUM;
    case TokenType::AVG:
      return AggFunc::AVG;
    case TokenType::MIN:
      return AggFunc::MIN;
    case TokenType::MAX:
      return AggFunc::MAX;
    default:
      return AggFunc::NONE;
    }
  }

  static std::string tokenTypeName(TokenType t) {
    switch (t) {
    case TokenType::IDENTIFIER:
      return "IDENTIFIER";
    case TokenType::STRING_LITERAL:
      return "STRING";
    case TokenType::NUMBER_LITERAL:
      return "NUMBER";
    case TokenType::LPAREN:
      return "(";
    case TokenType::RPAREN:
      return ")";
    case TokenType::COMMA:
      return ",";
    case TokenType::BY:
      return "BY";
    case TokenType::FROM:
      return "FROM";
    default:
      return "TOKEN";
    }
  }
};

} // namespace pcsql
