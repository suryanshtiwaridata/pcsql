#pragma once

#include "../core/table.h"
#include "parser.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace pcsql {

// The executor takes a table-lookup function to avoid circular dependency
// with Database. The Database provides this callback.
using TableLookupFn =
    std::function<std::shared_ptr<Table>(const std::string &)>;

class SQLExecutor {
public:
  static std::shared_ptr<Table> execute(TableLookupFn getTable,
                                        const std::string &sql) {
    auto stmt = SQLParser::parse(sql);

    switch (stmt.type) {
    case StatementType::SELECT:
      return executeSelect(getTable, stmt.select);
    case StatementType::INSERT:
      return executeInsert(getTable, stmt.insert);
    case StatementType::DELETE:
      return executeDelete(getTable, stmt.del);
    default:
      throw std::runtime_error("Unsupported statement type");
    }
  }

private:
  // ── SELECT ──────────────────────────────────────────────────────────
  static std::shared_ptr<Table> executeSelect(TableLookupFn getTable,
                                              const SelectStatement &sel) {
    auto srcTable = getTable(sel.tableName);

    // 1. collect matching row indices
    std::vector<size_t> rows;
    for (size_t r = 0; r < srcTable->rowCount(); ++r) {
      if (!sel.hasWhere || evaluateWhere(*srcTable, r, sel.where))
        rows.push_back(r);
    }

    // 2. GROUP BY?
    if (!sel.groupBy.empty()) {
      return executeGroupBy(*srcTable, sel, rows);
    }

    // 3. check for aggregates without GROUP BY → single-row result
    bool hasAgg = false;
    for (const auto &sc : sel.columns)
      if (sc.agg != AggFunc::NONE) {
        hasAgg = true;
        break;
      }

    if (hasAgg) {
      return executeAggregateNoGroup(*srcTable, sel, rows);
    }

    // 4. build result table
    auto result = std::make_shared<Table>("result");

    // resolve columns
    std::vector<std::string> colNames;
    if (sel.columns.size() == 1 && sel.columns[0].isStar) {
      colNames = srcTable->columnNames();
    } else {
      for (const auto &sc : sel.columns) {
        if (sc.isStar) {
          auto all = srcTable->columnNames();
          colNames.insert(colNames.end(), all.begin(), all.end());
        } else {
          colNames.push_back(sc.name);
        }
      }
    }

    for (size_t i = 0; i < colNames.size(); ++i) {
      std::string alias = colNames[i];
      for (const auto &sc : sel.columns) {
        if (sc.name == colNames[i] && !sc.alias.empty()) {
          alias = sc.alias;
          break;
        }
      }
      result->addColumn(alias);
    }

    for (size_t r : rows) {
      std::vector<std::string> row;
      for (const auto &cn : colNames)
        row.push_back(srcTable->getColumn(cn).getString(r));
      result->addRow(row);
    }

    // 5. DISTINCT
    if (sel.distinct) {
      applyDistinct(*result);
    }

    // 6. ORDER BY
    if (!sel.orderBy.empty()) {
      applyOrderBy(*result, sel.orderBy);
    }

    // 7. LIMIT
    if (sel.limit >= 0) {
      applyLimit(*result, static_cast<size_t>(sel.limit));
    }

    result->inferTypes();
    return result;
  }

  // ── GROUP BY ────────────────────────────────────────────────────────
  static std::shared_ptr<Table>
  executeGroupBy(const Table &src, const SelectStatement &sel,
                 const std::vector<size_t> &rows) {
    std::map<std::vector<std::string>, std::vector<size_t>> groups;
    for (size_t r : rows) {
      std::vector<std::string> key;
      for (const auto &gb : sel.groupBy)
        key.push_back(src.getColumn(gb).getString(r));
      groups[key].push_back(r);
    }

    auto result = std::make_shared<Table>("result");

    for (const auto &sc : sel.columns) {
      std::string name = sc.alias.empty()
                             ? (sc.agg != AggFunc::NONE
                                    ? aggFuncName(sc.agg) + "(" + sc.name + ")"
                                    : sc.name)
                             : sc.alias;
      result->addColumn(name);
    }

    for (const auto &[key, groupRows] : groups) {
      std::vector<std::string> row;
      for (const auto &sc : sel.columns) {
        if (sc.agg == AggFunc::NONE) {
          row.push_back(src.getColumn(sc.name).getString(groupRows[0]));
        } else {
          row.push_back(computeAggregate(src, sc.name, sc.agg, groupRows));
        }
      }
      result->addRow(row);
    }

    if (!sel.orderBy.empty())
      applyOrderBy(*result, sel.orderBy);

    if (sel.limit >= 0)
      applyLimit(*result, static_cast<size_t>(sel.limit));

    result->inferTypes();
    return result;
  }

  // ── aggregate without group ─────────────────────────────────────────
  static std::shared_ptr<Table>
  executeAggregateNoGroup(const Table &src, const SelectStatement &sel,
                          const std::vector<size_t> &rows) {
    auto result = std::make_shared<Table>("result");

    for (const auto &sc : sel.columns) {
      std::string name = sc.alias.empty()
                             ? aggFuncName(sc.agg) + "(" + sc.name + ")"
                             : sc.alias;
      result->addColumn(name);
    }

    std::vector<std::string> row;
    for (const auto &sc : sel.columns)
      row.push_back(computeAggregate(src, sc.name, sc.agg, rows));
    result->addRow(row);

    result->inferTypes();
    return result;
  }

  // ── compute a single aggregate ──────────────────────────────────────
  static std::string computeAggregate(const Table &src,
                                      const std::string &colName, AggFunc agg,
                                      const std::vector<size_t> &rows) {
    if (agg == AggFunc::COUNT) {
      if (colName == "*")
        return std::to_string(rows.size());
      size_t cnt = 0;
      const auto &col = src.getColumn(colName);
      for (size_t r : rows)
        if (!col.isNull(r))
          ++cnt;
      return std::to_string(cnt);
    }

    const auto &col = src.getColumn(colName);

    if (agg == AggFunc::SUM) {
      double sum = 0;
      for (size_t r : rows)
        if (!col.isNull(r))
          sum += col.getNumeric(r);
      return formatNumber(sum);
    }

    if (agg == AggFunc::AVG) {
      double sum = 0;
      size_t cnt = 0;
      for (size_t r : rows)
        if (!col.isNull(r)) {
          sum += col.getNumeric(r);
          ++cnt;
        }
      return cnt > 0 ? formatNumber(sum / cnt) : "0";
    }

    if (agg == AggFunc::MIN) {
      if (rows.empty())
        return "";
      size_t minIdx = rows[0];
      for (size_t r : rows)
        if (col.compare(r, minIdx) < 0)
          minIdx = r;
      return col.getString(minIdx);
    }

    if (agg == AggFunc::MAX) {
      if (rows.empty())
        return "";
      size_t maxIdx = rows[0];
      for (size_t r : rows)
        if (col.compare(r, maxIdx) > 0)
          maxIdx = r;
      return col.getString(maxIdx);
    }

    return "";
  }

  // ── WHERE evaluation ────────────────────────────────────────────────
  static bool evaluateWhere(const Table &src, size_t row,
                            const WhereClause &wc) {
    if (wc.conditions.empty())
      return true;

    bool result = evaluateCondition(src, row, wc.conditions[0]);

    for (size_t i = 0; i < wc.logicOps.size(); ++i) {
      bool next = evaluateCondition(src, row, wc.conditions[i + 1]);
      if (wc.logicOps[i] == LogicOp::AND)
        result = result && next;
      else
        result = result || next;
    }

    return result;
  }

  static bool evaluateCondition(const Table &src, size_t row,
                                const Condition &cond) {
    const auto &col = src.getColumn(cond.column);
    int cmp = col.compareToLiteral(row, cond.value);

    switch (cond.op) {
    case CondOp::EQ:
      return cmp == 0;
    case CondOp::NEQ:
      return cmp != 0;
    case CondOp::LT:
      return cmp < 0;
    case CondOp::GT:
      return cmp > 0;
    case CondOp::LTE:
      return cmp <= 0;
    case CondOp::GTE:
      return cmp >= 0;
    case CondOp::LIKE:
      return matchLike(col.getString(row), cond.value);
    default:
      return false;
    }
  }

  // ── LIKE pattern matching ───────────────────────────────────────────
  static bool matchLike(const std::string &str, const std::string &pattern) {
    std::string re = "^";
    for (char c : pattern) {
      if (c == '%')
        re += ".*";
      else if (c == '_')
        re += ".";
      else if (std::string("^$.|?*+()[]{}\\").find(c) != std::string::npos)
        re += std::string("\\") + c;
      else
        re += c;
    }
    re += "$";

    try {
      return std::regex_match(str, std::regex(re, std::regex::icase));
    } catch (...) {
      return false;
    }
  }

  // ── ORDER BY ────────────────────────────────────────────────────────
  static void applyOrderBy(Table &tbl,
                           const std::vector<OrderByClause> &orderBy) {
    size_t nRows = tbl.rowCount();
    if (nRows <= 1)
      return;

    tbl.inferTypes();

    std::vector<size_t> indices(nRows);
    std::iota(indices.begin(), indices.end(), 0);

    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
      for (const auto &ob : orderBy) {
        int colIdx = -1;
        for (size_t c = 0; c < tbl.columns.size(); ++c) {
          if (tbl.columns[c].name == ob.column) {
            colIdx = static_cast<int>(c);
            break;
          }
        }
        if (colIdx < 0)
          continue;

        int cmp = tbl.columns[colIdx].compare(a, b);
        if (cmp != 0)
          return ob.ascending ? (cmp < 0) : (cmp > 0);
      }
      return false;
    });

    for (auto &col : tbl.columns) {
      std::vector<std::string> sorted;
      sorted.reserve(nRows);
      for (size_t idx : indices)
        sorted.push_back(col.values[idx]);
      col.values = std::move(sorted);
    }
  }

  // ── DISTINCT ────────────────────────────────────────────────────────
  static void applyDistinct(Table &tbl) {
    std::set<std::vector<std::string>> seen;
    std::vector<size_t> keep;

    for (size_t r = 0; r < tbl.rowCount(); ++r) {
      auto row = tbl.getRow(r);
      if (seen.insert(row).second)
        keep.push_back(r);
    }

    if (keep.size() == tbl.rowCount())
      return;

    for (auto &col : tbl.columns) {
      std::vector<std::string> filtered;
      for (size_t idx : keep)
        filtered.push_back(col.values[idx]);
      col.values = std::move(filtered);
    }
  }

  // ── LIMIT ───────────────────────────────────────────────────────────
  static void applyLimit(Table &tbl, size_t limit) {
    if (limit >= tbl.rowCount())
      return;
    for (auto &col : tbl.columns)
      col.values.resize(limit);
  }

  // ── INSERT ──────────────────────────────────────────────────────────
  static std::shared_ptr<Table> executeInsert(TableLookupFn getTable,
                                              const InsertStatement &ins) {
    auto tbl = getTable(ins.tableName);

    for (const auto &rowVals : ins.rows) {
      if (!ins.columns.empty()) {
        std::vector<std::string> row(tbl->columnCount(), "");
        for (size_t i = 0; i < ins.columns.size(); ++i) {
          size_t ci = tbl->columnIndex[ins.columns[i]];
          row[ci] = (i < rowVals.size()) ? rowVals[i] : "";
        }
        tbl->addRow(row);
      } else {
        tbl->addRow(rowVals);
      }
    }

    tbl->inferTypes();

    auto result = std::make_shared<Table>("result");
    result->addColumn("status");
    result->addRow({std::to_string(ins.rows.size()) + " row(s) inserted"});
    return result;
  }

  // ── DELETE ──────────────────────────────────────────────────────────
  static std::shared_ptr<Table> executeDelete(TableLookupFn getTable,
                                              const DeleteStatement &del) {
    auto tbl = getTable(del.tableName);

    size_t deleted = 0;
    if (del.hasWhere) {
      std::vector<size_t> toDelete;
      for (size_t r = 0; r < tbl->rowCount(); ++r) {
        if (evaluateWhere(*tbl, r, del.where))
          toDelete.push_back(r);
      }
      for (auto it = toDelete.rbegin(); it != toDelete.rend(); ++it) {
        tbl->deleteRow(*it);
        ++deleted;
      }
    } else {
      deleted = tbl->rowCount();
      for (auto &col : tbl->columns)
        col.values.clear();
    }

    auto result = std::make_shared<Table>("result");
    result->addColumn("status");
    result->addRow({std::to_string(deleted) + " row(s) deleted"});
    return result;
  }

  // ── helpers ─────────────────────────────────────────────────────────
  static std::string aggFuncName(AggFunc f) {
    switch (f) {
    case AggFunc::COUNT:
      return "COUNT";
    case AggFunc::SUM:
      return "SUM";
    case AggFunc::AVG:
      return "AVG";
    case AggFunc::MIN:
      return "MIN";
    case AggFunc::MAX:
      return "MAX";
    default:
      return "?";
    }
  }

  static std::string formatNumber(double v) {
    if (v == std::floor(v) && std::abs(v) < 1e15)
      return std::to_string(static_cast<long long>(v));
    std::ostringstream oss;
    oss << v;
    return oss.str();
  }
};

} // namespace pcsql
