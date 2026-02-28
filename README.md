# pcsql — SQL on Files

`pcsql` is a high-performance, interactive REPL for exploring data files (CSV, JSON) and REST APIs using a fast, custom-built, columnar C++ engine with a modern keyword-based pipeline DSL.

No more writing one-off Python scripts with `pandas` or `requests` just to explore some data. Point `pcsql` at a file or an API and start analyzing instantly.

## Features

- **Blazing Fast Columnar Engine:** Written in C++ from scratch for high performance.
- **Interactive REPL:** Auto-formatting tables, command history, and clear error messages.
- **REST API Support:** Fetch and query JSON APIs directly without writing any code.
- **Nested JSON Unpacking:** Automatically flattens nested JSON objects (e.g., `address:geo:lat`).
- **Multi-File Glob Loading:** Point it at `sales_YYYYMMDD.csv` and it will automatically merge all matching daily files and inject a `filedate` column.
- **Keyword Pipeline DSL:** Intuitive, bash-like piping (`|` or `=>`) for data manipulation:
  ```sql
  groupby city | sum amount | total_amount => sort total_amount desc => limit 5
  ```

## Installation

Ensure you have a C++17 compatible compiler and CMake, then install via `pip`:

```bash
git clone https://github.com/yourusername/pcsql.git
cd pcsql
pip install .
```

## Quick Start

Launch the interactive REPL:
```bash
pcsql
```

### Loading Local Files

Load a CSV or JSON file into memory:
```sql
pcsql> load "data/employees.csv"
  Loaded: employees (data/employees.csv)
  Table: employees
  name         STRING
  joined_date  DATE
  salary       INTEGER
```

### Fetching from APIs

Fetch data directly from a REST API. `pcsql` will automatically parse JSON arrays and flatten any nested dictionaries.

```sql
pcsql> fetch "https://jsonplaceholder.typicode.com/users" as users
  Fetching https://jsonplaceholder.typicode.com/users ...
  ✓ Fetched → table 'users' (15 columns, 10 rows)
  Active table: users
```

You can target nested arrays using `--path` and pass auth headers using `--header`:
```sql
pcsql> fetch "https://api.example.com/data" as my_data --path response.results --header Authorization:Bearer_token
```

## The Pipeline DSL

`pcsql` uses a modern pipeline syntax inspired by Bash and dataframes. Commands are chained together using `=>` (or `|` for aggregate pairs).

**Available Commands:**
- `show`: Select all columns
- `head <n>`: Equivalent to limit <n>
- `columns col1 col2 ...`: Select specific columns
- `filter <col> <op> <val>`: Filter rows (e.g., `filter age > 30`)
- `sort <col> [asc|desc]`: Order results
- `groupby <col> | <agg_func> <agg_col> | <alias>`: Group and aggregate
- `limit <n>`: Limit number of rows
- `count`: Quick total row count

### Examples

**Filter, Sort, and Limit:**
```sql
pcsql(employees)> filter salary > 50000 => sort joined_date desc => limit 3
```

**Group By and Aggregate:**
```sql
pcsql(sales)> groupby city | sum amount | total_revenue | count | num_sales => sort total_revenue desc
```

**Querying Flattened JSON Data:**
```sql
pcsql(users)> groupby address:city | count | city_users => sort city_users desc
```

## Native SQL Support

Prefer standard SQL? You can bypass the pipeline DSL by prefixing your query with `sql`:
```sql
pcsql(users)> sql SELECT address:city, COUNT(*) as c FROM users GROUP BY address:city ORDER BY c DESC
```

## Core Commands

- `load "filepath"`: Load a CSV or JSON file.
- `fetch "url" as table`: Fetch data from an API.
- `tables`: List all loaded tables.
- `use table`: Switch the active table.
- `schema [table]`: Show the schema of the active (or specified) table.
- `save "output.csv"`: Export the active table to a CSV file.
- `exit` or `quit`: Leave the REPL.
