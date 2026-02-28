#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include "core/database_impl.h"

namespace py = pybind11;

// ── helper: convert Table to list of dicts ──────────────────────────────
static py::list tableToDict(const std::shared_ptr<pcsql::Table> &tbl) {
  py::list rows;
  auto colNames = tbl->columnNames();

  for (size_t r = 0; r < tbl->rowCount(); ++r) {
    py::dict row;
    for (size_t c = 0; c < colNames.size(); ++c) {
      const auto &col = tbl->columns[c];
      const auto &val = col.values[r];

      // return typed Python values
      if (col.type == pcsql::ColumnType::INTEGER && !col.isNull(r)) {
        try {
          row[py::cast(colNames[c])] = col.getInt(r);
          continue;
        } catch (...) {
        }
      }
      if (col.type == pcsql::ColumnType::FLOAT && !col.isNull(r)) {
        try {
          row[py::cast(colNames[c])] = col.getFloat(r);
          continue;
        } catch (...) {
        }
      }
      if (col.type == pcsql::ColumnType::BOOLEAN && !col.isNull(r)) {
        row[py::cast(colNames[c])] = col.getBool(r);
        continue;
      }
      if (col.isNull(r)) {
        row[py::cast(colNames[c])] = py::none();
        continue;
      }
      row[py::cast(colNames[c])] = val;
    }
    rows.append(row);
  }
  return rows;
}

// ── pybind11 module ─────────────────────────────────────────────────────
PYBIND11_MODULE(_pcsql, m) {
  m.doc() = "pcsql — SQL on files, powered by a columnar C++ engine";

  py::class_<pcsql::Database>(m, "Database")
      .def(py::init<>())
      .def("load", &pcsql::Database::load, py::arg("path"),
           "Load a file (CSV or JSON). Table name = filename stem.")
      .def("load_csv", &pcsql::Database::loadCSV, py::arg("table_name"),
           py::arg("path"), "Load a CSV file with a specific table name.")
      .def("load_json", &pcsql::Database::loadJSON, py::arg("table_name"),
           py::arg("path"), "Load a JSON file with a specific table name.")
      .def(
          "execute",
          [](pcsql::Database &self, const std::string &sql) {
            auto result = self.execute(sql);
            return tableToDict(result);
          },
          py::arg("sql"), "Execute SQL and return results as a list of dicts.")
      .def(
          "execute_raw",
          [](pcsql::Database &self, const std::string &sql) {
            auto result = self.execute(sql);
            return result->toString();
          },
          py::arg("sql"), "Execute SQL and return a formatted table string.")
      .def("list_tables", &pcsql::Database::listTables,
           "List all loaded table names.")
      .def(
          "get_table_schema",
          [](const pcsql::Database &self, const std::string &name) {
            auto tbl = self.getTable(name);
            py::list schema;
            for (const auto &col : tbl->columns) {
              py::dict d;
              d["name"] = col.name;
              d["type"] = pcsql::columnTypeToString(col.type);
              schema.append(d);
            }
            return schema;
          },
          py::arg("table_name"), "Get column names and types for a table.")
      .def("has_table", &pcsql::Database::hasTable, py::arg("table_name"),
           "Check if a table exists.");
}
