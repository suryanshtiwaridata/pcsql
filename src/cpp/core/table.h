#pragma once

#include "column.h"
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace pcsql {

class Table {
public:
  std::string name;
  std::vector<Column> columns;
  std::unordered_map<std::string, size_t> columnIndex; // name → position

  Table() = default;
  explicit Table(const std::string &name) : name(name) {}

  // ── schema operations ───────────────────────────────────────────────
  void addColumn(const std::string &colName) {
    columnIndex[colName] = columns.size();
    columns.emplace_back(colName);
  }

  bool hasColumn(const std::string &colName) const {
    return columnIndex.count(colName) > 0;
  }

  Column &getColumn(const std::string &colName) {
    auto it = columnIndex.find(colName);
    if (it == columnIndex.end())
      throw std::runtime_error("Column not found: " + colName);
    return columns[it->second];
  }

  const Column &getColumn(const std::string &colName) const {
    auto it = columnIndex.find(colName);
    if (it == columnIndex.end())
      throw std::runtime_error("Column not found: " + colName);
    return columns[it->second];
  }

  size_t columnCount() const { return columns.size(); }

  std::vector<std::string> columnNames() const {
    std::vector<std::string> names;
    names.reserve(columns.size());
    for (const auto &c : columns)
      names.push_back(c.name);
    return names;
  }

  // ── row operations ──────────────────────────────────────────────────
  size_t rowCount() const { return columns.empty() ? 0 : columns[0].size(); }

  void addRow(const std::vector<std::string> &row) {
    if (row.size() != columns.size())
      throw std::runtime_error("Row size mismatch: expected " +
                               std::to_string(columns.size()) + ", got " +
                               std::to_string(row.size()));
    for (size_t i = 0; i < columns.size(); ++i)
      columns[i].addValue(row[i]);
  }

  std::vector<std::string> getRow(size_t idx) const {
    std::vector<std::string> row;
    row.reserve(columns.size());
    for (const auto &c : columns)
      row.push_back(c.values.at(idx));
    return row;
  }

  void deleteRow(size_t idx) {
    for (auto &c : columns)
      c.values.erase(c.values.begin() + static_cast<long>(idx));
  }

  // ── type inference for all columns ──────────────────────────────────
  void inferTypes() {
    for (auto &c : columns)
      c.inferType();
  }

  // ── pretty-print ────────────────────────────────────────────────────
  std::string toString() const {
    if (columns.empty())
      return "(empty table)\n";

    size_t nRows = rowCount();
    size_t nCols = columnCount();

    // compute column widths
    std::vector<size_t> widths(nCols);
    for (size_t c = 0; c < nCols; ++c) {
      widths[c] = columns[c].name.size();
      for (size_t r = 0; r < nRows; ++r)
        widths[c] = std::max(widths[c], columns[c].values[r].size());
    }

    std::ostringstream out;

    // header separator
    auto sep = [&]() {
      out << "+";
      for (size_t c = 0; c < nCols; ++c)
        out << std::string(widths[c] + 2, '-') << "+";
      out << "\n";
    };

    sep();
    // header
    out << "|";
    for (size_t c = 0; c < nCols; ++c)
      out << " " << std::left << std::setw(static_cast<int>(widths[c]))
          << columns[c].name << " |";
    out << "\n";
    sep();

    // rows
    for (size_t r = 0; r < nRows; ++r) {
      out << "|";
      for (size_t c = 0; c < nCols; ++c)
        out << " " << std::left << std::setw(static_cast<int>(widths[c]))
            << columns[c].values[r] << " |";
      out << "\n";
    }
    sep();

    out << nRows << " row(s)\n";
    return out.str();
  }
};

} // namespace pcsql
