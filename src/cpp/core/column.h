#pragma once

#include <algorithm>
#include <cmath>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace pcsql {

enum class ColumnType {
  STRING,
  INTEGER,
  FLOAT,
  BOOLEAN,
  DATE,
  NULL_TYPE,
  INFERRED // not yet determined
};

inline std::string columnTypeToString(ColumnType t) {
  switch (t) {
  case ColumnType::STRING:
    return "STRING";
  case ColumnType::INTEGER:
    return "INTEGER";
  case ColumnType::FLOAT:
    return "FLOAT";
  case ColumnType::BOOLEAN:
    return "BOOLEAN";
  case ColumnType::DATE:
    return "DATE";
  case ColumnType::NULL_TYPE:
    return "NULL";
  default:
    return "UNKNOWN";
  }
}

// ─── Date utilities ────────────────────────────────────────────────────────
struct ParsedDate {
  int year = 0, month = 0, day = 0;
  int hour = 0, minute = 0, second = 0;
  bool valid = false;

  // Convert to comparable integer: YYYYMMDDHHMMSS
  long long toSortKey() const {
    return (long long)year * 10000000000LL + (long long)month * 100000000LL +
           (long long)day * 1000000LL + (long long)hour * 10000LL +
           (long long)minute * 100LL + (long long)second;
  }
};

inline ParsedDate parseDate(const std::string &s) {
  ParsedDate d;

  // ── Regex patterns for common date formats ────────────────────────

  // YYYY-MM-DD or YYYY/MM/DD (with optional time HH:MM:SS or HH:MM)
  std::regex iso_re(
      R"((\d{4})[-/](\d{1,2})[-/](\d{1,2})(?:[T ](\d{1,2}):(\d{2})(?::(\d{2}))?)?)");
  // MM/DD/YYYY or MM-DD-YYYY
  std::regex mdy_re(
      R"((\d{1,2})[-/](\d{1,2})[-/](\d{4})(?:[T ](\d{1,2}):(\d{2})(?::(\d{2}))?)?)");
  // DD-Mon-YYYY or DD Mon YYYY (e.g., 15-Jan-2024, 15 Jan 2024)
  std::regex dmy_named_re(
      R"((\d{1,2})[-\s](Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)[-\s](\d{4}))",
      std::regex::icase);

  std::smatch m;

  // Try ISO format first (YYYY-MM-DD)
  if (std::regex_match(s, m, iso_re)) {
    d.year = std::stoi(m[1]);
    d.month = std::stoi(m[2]);
    d.day = std::stoi(m[3]);
    if (m[4].matched)
      d.hour = std::stoi(m[4]);
    if (m[5].matched)
      d.minute = std::stoi(m[5]);
    if (m[6].matched)
      d.second = std::stoi(m[6]);
    if (d.month >= 1 && d.month <= 12 && d.day >= 1 && d.day <= 31) {
      d.valid = true;
      return d;
    }
  }

  // Try MM/DD/YYYY or MM-DD-YYYY
  if (std::regex_match(s, m, mdy_re)) {
    int first = std::stoi(m[1]);
    int second = std::stoi(m[2]);
    d.year = std::stoi(m[3]);
    if (m[4].matched)
      d.hour = std::stoi(m[4]);
    if (m[5].matched)
      d.minute = std::stoi(m[5]);
    if (m[6].matched)
      d.second = std::stoi(m[6]);

    // Disambiguate: if first > 12, it's DD/MM/YYYY
    if (first > 12 && second <= 12) {
      d.day = first;
      d.month = second;
    } else {
      // Default: MM/DD/YYYY
      d.month = first;
      d.day = second;
    }

    if (d.month >= 1 && d.month <= 12 && d.day >= 1 && d.day <= 31 &&
        d.year >= 1) {
      d.valid = true;
      return d;
    }
  }

  // Try DD-Mon-YYYY
  if (std::regex_match(s, m, dmy_named_re)) {
    d.day = std::stoi(m[1]);
    std::string mon = m[2].str();
    // Lowercase first
    std::string monLower = mon;
    std::transform(monLower.begin(), monLower.end(), monLower.begin(),
                   ::tolower);

    static const char *months[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                   "jul", "aug", "sep", "oct", "nov", "dec"};
    for (int i = 0; i < 12; ++i) {
      if (monLower == months[i]) {
        d.month = i + 1;
        break;
      }
    }
    d.year = std::stoi(m[3]);

    if (d.month >= 1 && d.month <= 12 && d.day >= 1 && d.day <= 31) {
      d.valid = true;
      return d;
    }
  }

  return d; // valid == false
}

inline bool isDateString(const std::string &s) { return parseDate(s).valid; }

// ─── Column ────────────────────────────────────────────────────────────────
// Stores values as strings internally; type is inferred for query operations.
class Column {
public:
  std::string name;
  ColumnType type = ColumnType::INFERRED;
  std::vector<std::string> values;

  Column() = default;
  explicit Column(const std::string &name) : name(name) {}

  void addValue(const std::string &v) { values.push_back(v); }

  size_t size() const { return values.size(); }

  // ── type inference ──────────────────────────────────────────────────
  void inferType() {
    if (values.empty()) {
      type = ColumnType::NULL_TYPE;
      return;
    }

    bool allInt = true, allFloat = true, allBool = true, allNull = true,
         allDate = true;

    for (const auto &v : values) {
      if (v.empty() || v == "null" || v == "NULL" || v == "None")
        continue;
      allNull = false;

      // boolean?
      std::string lower = toLower(v);
      if (lower != "true" && lower != "false")
        allBool = false;

      // integer?
      if (!isInteger(v))
        allInt = false;

      // float?
      if (!isFloat(v))
        allFloat = false;

      // date?
      if (!isDateString(v))
        allDate = false;
    }

    if (allNull)
      type = ColumnType::NULL_TYPE;
    else if (allBool)
      type = ColumnType::BOOLEAN;
    else if (allInt)
      type = ColumnType::INTEGER;
    else if (allDate)
      type = ColumnType::DATE;
    else if (allFloat)
      type = ColumnType::FLOAT;
    else
      type = ColumnType::STRING;
  }

  // ── typed accessors ─────────────────────────────────────────────────
  long long getInt(size_t i) const {
    const auto &v = values.at(i);
    if (v.empty() || v == "null" || v == "NULL" || v == "None")
      return 0;
    return std::stoll(v);
  }

  double getFloat(size_t i) const {
    const auto &v = values.at(i);
    if (v.empty() || v == "null" || v == "NULL" || v == "None")
      return 0.0;
    return std::stod(v);
  }

  double getNumeric(size_t i) const {
    if (type == ColumnType::INTEGER)
      return static_cast<double>(getInt(i));
    if (type == ColumnType::FLOAT)
      return getFloat(i);
    return 0.0;
  }

  bool getBool(size_t i) const { return toLower(values.at(i)) == "true"; }

  const std::string &getString(size_t i) const { return values.at(i); }

  long long getDateKey(size_t i) const {
    const auto &v = values.at(i);
    if (v.empty() || v == "null" || v == "NULL" || v == "None")
      return 0;
    auto d = parseDate(v);
    return d.valid ? d.toSortKey() : 0;
  }

  bool isNull(size_t i) const {
    const auto &v = values.at(i);
    return v.empty() || v == "null" || v == "NULL" || v == "None";
  }

  // ── comparison (returns <0, 0, >0) ──────────────────────────────────
  int compare(size_t i, size_t j) const {
    if (type == ColumnType::INTEGER) {
      long long a = getInt(i), b = getInt(j);
      return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    if (type == ColumnType::FLOAT) {
      double a = getFloat(i), b = getFloat(j);
      return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    if (type == ColumnType::DATE) {
      long long a = getDateKey(i), b = getDateKey(j);
      return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    return values[i].compare(values[j]);
  }

  int compareToLiteral(size_t i, const std::string &literal) const {
    if (type == ColumnType::INTEGER) {
      long long a = getInt(i), b = std::stoll(literal);
      return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    if (type == ColumnType::FLOAT) {
      double a = getFloat(i), b = std::stod(literal);
      return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    if (type == ColumnType::DATE) {
      long long a = getDateKey(i);
      auto bd = parseDate(literal);
      long long b = bd.valid ? bd.toSortKey() : 0;
      return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    return values[i].compare(literal);
  }

private:
  static std::string toLower(const std::string &s) {
    std::string r = s;
    std::transform(r.begin(), r.end(), r.begin(), ::tolower);
    return r;
  }

  static bool isInteger(const std::string &s) {
    if (s.empty())
      return false;
    size_t start = (s[0] == '-' || s[0] == '+') ? 1 : 0;
    if (start >= s.size())
      return false;
    for (size_t i = start; i < s.size(); ++i)
      if (!std::isdigit(static_cast<unsigned char>(s[i])))
        return false;
    return true;
  }

  static bool isFloat(const std::string &s) {
    if (s.empty())
      return false;
    try {
      std::stod(s);
      return true;
    } catch (...) {
      return false;
    }
  }
};

} // namespace pcsql
