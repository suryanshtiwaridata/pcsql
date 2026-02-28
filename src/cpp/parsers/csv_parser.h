#pragma once

#include "../core/table.h"
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace pcsql {

class CSVParser {
public:
  static std::shared_ptr<Table> parse(const std::string &path) {
    std::ifstream file(path);
    if (!file.is_open())
      throw std::runtime_error("Cannot open CSV file: " + path);

    auto table = std::make_shared<Table>();
    std::string line;

    // ── parse header ────────────────────────────────────────────────
    if (!std::getline(file, line))
      throw std::runtime_error("CSV file is empty: " + path);

    auto headers = parseLine(line);
    for (const auto &h : headers)
      table->addColumn(sanitizeName(trim(h)));

    // ── parse rows ──────────────────────────────────────────────────
    while (std::getline(file, line)) {
      if (line.empty() || isAllWhitespace(line))
        continue;
      auto fields = parseLine(line);

      // pad or trim to match header count
      while (fields.size() < headers.size())
        fields.emplace_back("");
      if (fields.size() > headers.size())
        fields.resize(headers.size());

      for (size_t i = 0; i < table->columnCount(); ++i)
        table->columns[i].addValue(trim(fields[i]));
    }

    return table;
  }

private:
  // RFC 4180-compliant CSV line parser (handles quoted fields)
  static std::vector<std::string> parseLine(const std::string &line) {
    std::vector<std::string> fields;
    std::string field;
    bool inQuotes = false;

    for (size_t i = 0; i < line.size(); ++i) {
      char c = line[i];

      if (inQuotes) {
        if (c == '"') {
          // escaped quote ""
          if (i + 1 < line.size() && line[i + 1] == '"') {
            field += '"';
            ++i;
          } else {
            inQuotes = false;
          }
        } else {
          field += c;
        }
      } else {
        if (c == '"') {
          inQuotes = true;
        } else if (c == ',') {
          fields.push_back(field);
          field.clear();
        } else if (c == '\r') {
          // skip carriage return
        } else {
          field += c;
        }
      }
    }
    fields.push_back(field);
    return fields;
  }

  static std::string trim(const std::string &s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
      return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
  }

  static bool isAllWhitespace(const std::string &s) {
    return s.find_first_not_of(" \t\r\n") == std::string::npos;
  }

  static std::string sanitizeName(const std::string &s) {
    std::string r = s;
    for (auto &c : r) {
      if (c == ' ' || c == '\t')
        c = '_';
    }
    return r;
  }
};

} // namespace pcsql
