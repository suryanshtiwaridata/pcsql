#pragma once

#include "../parsers/csv_parser.h"
#include "../parsers/json_parser.h"
#include "table.h"

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace pcsql {

// Forward declare — implementation provided in database_impl.h
class SQLExecutor;

class Database {
public:
  std::unordered_map<std::string, std::shared_ptr<Table>> tables;

  Database() = default;

  // ── load files ──────────────────────────────────────────────────────
  void loadCSV(const std::string &tableName, const std::string &path) {
    auto tbl = CSVParser::parse(path);
    tbl->name = tableName;
    tbl->inferTypes();
    tables[tableName] = tbl;
  }

  void loadJSON(const std::string &tableName, const std::string &path) {
    auto tbl = JSONParser::parse(path);
    tbl->name = tableName;
    tbl->inferTypes();
    tables[tableName] = tbl;
  }

  // Auto-detect format by extension
  void load(const std::string &path) {
    namespace fs = std::filesystem;
    fs::path p(path);
    if (!fs::exists(p))
      throw std::runtime_error("File not found: " + path);

    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

    std::string tableName = p.stem().string();

    if (ext == ".csv")
      loadCSV(tableName, path);
    else if (ext == ".json")
      loadJSON(tableName, path);
    else
      throw std::runtime_error("Unsupported file format: " + ext +
                               " (use .csv or .json)");
  }

  // ── query — defined in database_impl.h after SQLExecutor ────────────
  inline std::shared_ptr<Table> execute(const std::string &sql);

  // ── introspection ───────────────────────────────────────────────────
  std::vector<std::string> listTables() const {
    std::vector<std::string> names;
    for (const auto &[k, _] : tables)
      names.push_back(k);
    std::sort(names.begin(), names.end());
    return names;
  }

  std::shared_ptr<Table> getTable(const std::string &name) const {
    auto it = tables.find(name);
    if (it == tables.end())
      throw std::runtime_error("Table not found: " + name);
    return it->second;
  }

  bool hasTable(const std::string &name) const {
    return tables.count(name) > 0;
  }
};

} // namespace pcsql
