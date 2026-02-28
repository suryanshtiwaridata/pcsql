#pragma once

#include "../core/table.h"
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>

namespace pcsql {

using json = nlohmann::json;

class JSONParser {
public:
  static std::shared_ptr<Table> parse(const std::string &path) {
    std::ifstream file(path);
    if (!file.is_open())
      throw std::runtime_error("Cannot open JSON file: " + path);

    json data;
    try {
      file >> data;
    } catch (const json::parse_error &e) {
      throw std::runtime_error("JSON parse error in " + path + ": " + e.what());
    }

    if (!data.is_array())
      throw std::runtime_error("JSON file must contain a top-level array: " +
                               path);

    if (data.empty())
      return std::make_shared<Table>();

    auto table = std::make_shared<Table>();

    // ── collect all unique keys (preserving first-seen order) ────────
    std::vector<std::string> keys;
    std::set<std::string> seen;
    for (const auto &obj : data) {
      if (!obj.is_object())
        throw std::runtime_error(
            "Each element in JSON array must be an object");
      for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (seen.find(it.key()) == seen.end()) {
          keys.push_back(it.key());
          seen.insert(it.key());
        }
      }
    }

    for (const auto &k : keys)
      table->addColumn(sanitizeName(k));

    // ── populate rows ───────────────────────────────────────────────
    for (const auto &obj : data) {
      for (const auto &k : keys) {
        std::string val;
        if (obj.contains(k)) {
          const auto &v = obj[k];
          if (v.is_null())
            val = "";
          else if (v.is_string())
            val = v.get<std::string>();
          else if (v.is_boolean())
            val = v.get<bool>() ? "true" : "false";
          else
            val = v.dump(); // numbers, nested
        } else {
          val = ""; // missing key → null
        }
        table->columns[table->columnIndex[sanitizeName(k)]].addValue(val);
      }
    }

    return table;
  }

private:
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
