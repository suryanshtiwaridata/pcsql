#pragma once

// This file provides the implementation of Database::execute().
// It includes executor.h AFTER database.h is fully defined,
// breaking the circular dependency.

#include "../sql/executor.h"
#include "database.h"

namespace pcsql {

inline std::shared_ptr<Table> Database::execute(const std::string &sql) {
  // Capture `this` and provide a lambda as the table-lookup function
  auto lookup = [this](const std::string &name) -> std::shared_ptr<Table> {
    return this->getTable(name);
  };
  return SQLExecutor::execute(lookup, sql);
}

} // namespace pcsql
