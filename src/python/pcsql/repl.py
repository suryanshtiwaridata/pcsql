"""pcsql REPL — interactive keyword-based SQL shell for files."""

import sys
import os
import re
import csv
import json as jsonlib
import glob
import tempfile
import atexit
from pathlib import Path
from urllib.request import Request, urlopen
from urllib.error import URLError, HTTPError

# ── readline for arrow-key history & line editing ────────────────────────
try:
    import readline
except ImportError:
    readline = None

HISTORY_FILE = os.path.expanduser("~/.pcsql_history")


def _setup_readline():
    if readline is None:
        return
    if os.path.exists(HISTORY_FILE):
        try:
            readline.read_history_file(HISTORY_FILE)
        except OSError:
            pass
    readline.set_history_length(1000)
    atexit.register(_save_history)


def _save_history():
    if readline is None:
        return
    try:
        readline.write_history_file(HISTORY_FILE)
    except OSError:
        pass


try:
    from pcsql._pcsql import Database
except ImportError:
    print("ERROR: pcsql native module not found. Install with: pip install .")
    sys.exit(1)


BANNER = r"""
    ╔═══════════════════════════════════════════════╗
    ║   ____   ____ ____   ___  _                   ║
    ║  |  _ \ / ___/ ___| / _ \| |                  ║
    ║  | |_) | |   \___ \| | | | |                  ║
    ║  |  __/| |___ ___) | |_| | |___               ║
    ║  |_|    \____|____/ \__\_\_____|               ║
    ║                                               ║
    ║  SQL on Files — Columnar C++ Engine            ║
    ║  Type 'help' for available commands            ║
    ╚═══════════════════════════════════════════════╝
"""

HELP_TEXT = """
  ── Data Commands ──────────────────────────────────────────
    load "filepath"                   Load a CSV or JSON file
    load "file_YYYYMMDD.csv"          Load all date-partitioned files as one
                                      table, adds 'filedate' column
    tables                            List all loaded tables
    use <table>                       Set the active table
    schema [table]                    Show column names and types
    show                              Display all rows
    head [N]                          Show first N rows (default 10)

  ── Query Commands (chainable with =>) ─────────────────────
    columns col1 col2 ...             Select specific columns
    filter col > value                Filter rows (=, !=, <, >, <=, >=, like)
    sort col [asc|desc]               Sort by a column
    limit N                           Limit to N rows
    distinct                          Remove duplicate rows
    count                             Count total rows

  ── Aggregation (pipe | for agg pairs) ─────────────────────
    groupby col | agg [col] | alias   Group and aggregate

  ── Chaining with => ───────────────────────────────────────
    filter col > 30 => sort col desc => limit 5
    filter city = NYC => groupby city | sum salary | total
    columns name age => sort age desc

  ── Write Commands ─────────────────────────────────────────
    insert val1, val2, ...            Insert a row into active table
    delete col > value                Delete matching rows
    save "filepath"                   Save active table to file

  ── API ────────────────────────────────────────────────────
    fetch "URL" as <table>            Fetch JSON from an API
    fetch "URL" as <table> --path x.y Extract nested array at key path
    fetch "URL" as <table> --header k:v  Add request header

  ── Other ──────────────────────────────────────────────────
    sql <raw SQL>                     Execute raw SQL directly
    help                              Show this help
    exit / quit                       Exit pcsql
"""

AGG_KEYWORDS = {'count', 'sum', 'avg', 'min', 'max'}

# ── Date-pattern regex for YYYYMMDD in filenames ──────────────────────────
DATE_PATTERN = re.compile(r'YYYYMMDD')
DATE_EXTRACT = re.compile(r'(\d{4})(\d{2})(\d{2})')


def _detect_date_pattern(filepath):
    """
    Check if filepath contains literal 'YYYYMMDD'.
    Returns (glob_pattern, True) if it does, else (filepath, False).
    """
    fname = os.path.basename(filepath)
    if 'YYYYMMDD' in fname:
        # Replace YYYYMMDD with glob wildcard
        glob_name = fname.replace('YYYYMMDD', '*')
        directory = os.path.dirname(filepath) or '.'
        glob_path = os.path.join(directory, glob_name)
        return glob_path, True
    return filepath, False


def _extract_filedate(filename):
    """Extract YYYYMMDD date from a filename, return as YYYY-MM-DD."""
    stem = Path(filename).stem
    # Find 8-digit sequence that looks like a date
    m = DATE_EXTRACT.search(stem)
    if m:
        year, month, day = m.group(1), m.group(2), m.group(3)
        return f"{year}-{month}-{day}"
    return ""


def _load_multi_files(db, filepath_pattern, table_name):
    """
    Load multiple date-partitioned files into one table with a filedate column.
    Returns (table_name, file_count, row_count).
    """
    matched = sorted(glob.glob(filepath_pattern))
    if not matched:
        raise FileNotFoundError(f"No files match pattern: {filepath_pattern}")

    ext = Path(matched[0]).suffix.lower()
    all_rows = []
    headers = None

    for fpath in matched:
        filedate = _extract_filedate(fpath)

        if ext in ('.json',):
            with open(fpath, 'r') as f:
                data = jsonlib.load(f)
            if not isinstance(data, list):
                raise ValueError(f"JSON must be array: {fpath}")
            if data:
                if headers is None:
                    # Collect all keys + filedate
                    keys = []
                    seen = set()
                    for obj in data:
                        for k in obj:
                            sanitized = k.replace(' ', '_').replace('\t', '_')
                            if sanitized not in seen:
                                keys.append(sanitized)
                                seen.add(sanitized)
                    headers = keys + ['filedate']

                for obj in data:
                    row = []
                    for h in headers[:-1]:  # exclude filedate
                        # Find original key (might have space)
                        val = ""
                        for orig_k in obj:
                            if orig_k.replace(' ', '_').replace('\t', '_') == h:
                                v = obj[orig_k]
                                if v is None:
                                    val = ""
                                elif isinstance(v, bool):
                                    val = "true" if v else "false"
                                elif isinstance(v, str):
                                    val = v
                                else:
                                    val = str(v)
                                break
                        row.append(val)
                    row.append(filedate)
                    all_rows.append(row)
        else:
            # CSV
            with open(fpath, 'r', newline='') as f:
                reader = csv.reader(f)
                file_headers = next(reader, None)
                if file_headers is None:
                    continue

                # Sanitize headers
                file_headers = [h.strip().replace(' ', '_').replace('\t', '_') for h in file_headers]

                if headers is None:
                    headers = file_headers + ['filedate']

                for csv_row in reader:
                    # Pad/trim to match header count (minus filedate)
                    while len(csv_row) < len(file_headers):
                        csv_row.append('')
                    csv_row = csv_row[:len(file_headers)]
                    csv_row.append(filedate)
                    all_rows.append(csv_row)

    if not headers or not all_rows:
        raise ValueError("No data found in matched files")

    # Write combined data to temp CSV
    tmp = tempfile.NamedTemporaryFile(
        mode='w', suffix='.csv', prefix=f'{table_name}_',
        delete=False, newline=''
    )
    try:
        writer = csv.writer(tmp)
        writer.writerow(headers)
        writer.writerows(all_rows)
        tmp.close()

        # Load via C++ engine with custom table name
        db.load_csv(table_name, tmp.name)
        return table_name, len(matched), len(all_rows)
    finally:
        try:
            os.unlink(tmp.name)
        except OSError:
            pass


def _fetch_api(db, url, table_name, json_path=None, headers=None):
    """
    Fetch JSON from a REST API and load as a table.
    Returns (table_name, row_count).
    """
    req = Request(url)
    req.add_header('Accept', 'application/json')
    req.add_header('User-Agent', 'pcsql/0.1')
    if headers:
        for k, v in headers.items():
            req.add_header(k, v)

    try:
        with urlopen(req, timeout=30) as resp:
            body = resp.read().decode('utf-8')
    except HTTPError as e:
        raise RuntimeError(f"HTTP {e.code}: {e.reason}")
    except URLError as e:
        raise RuntimeError(f"Connection failed: {e.reason}")

    data = jsonlib.loads(body)

    # Navigate to nested path if specified (e.g., "data.results")
    if json_path:
        for key in json_path.split('.'):
            if isinstance(data, dict) and key in data:
                data = data[key]
            else:
                raise ValueError(f"Key '{key}' not found in response")

    # Auto-detect: if data is a dict, look for the first array value
    if isinstance(data, dict):
        found = False
        for k, v in data.items():
            if isinstance(v, list) and v and isinstance(v[0], dict):
                data = v
                found = True
                break
        if not found:
            # Wrap single object as a 1-element array
            data = [data]

    if not isinstance(data, list):
        raise ValueError("API response is not a JSON array or object")

    if not data:
        raise ValueError("API returned empty data")

    def _flatten_dict(d, parent_key='', sep=':'):
        items = []
        for k, v in d.items():
            new_key = f"{parent_key}{sep}{k}" if parent_key else k
            if isinstance(v, dict) and v:
                items.extend(_flatten_dict(v, new_key, sep=sep).items())
            else:
                items.append((new_key, v))
        return dict(items)

    # Flatten all objects
    flattened_data = []
    for obj in data:
        if isinstance(obj, dict):
            flattened_data.append(_flatten_dict(obj))
        else:
            flattened_data.append(obj)

    # Collect all keys
    all_keys = []
    seen = set()
    for obj in flattened_data:
        if isinstance(obj, dict):
            for k in obj:
                sanitized = k.replace(' ', '_').replace('\t', '_')
                if sanitized not in seen:
                    all_keys.append(sanitized)
                    seen.add(sanitized)

    if not all_keys:
        raise ValueError("No columns found in API data")

    # Build CSV rows
    rows = []
    for obj in flattened_data:
        if not isinstance(obj, dict):
            continue
        row = []
        for h in all_keys:
            val = ""
            for orig_k in obj:
                if orig_k.replace(' ', '_').replace('\t', '_') == h:
                    v = obj[orig_k]
                    if v is None:
                        val = ""
                    elif isinstance(v, bool):
                        val = "true" if v else "false"
                    elif isinstance(v, list):
                        val = jsonlib.dumps(v)
                    elif isinstance(v, str):
                        val = v
                    else:
                        val = str(v)
                    break
            row.append(val)
        rows.append(row)

    # Write to temp CSV and load
    tmp = tempfile.NamedTemporaryFile(
        mode='w', suffix='.csv', prefix=f'{table_name}_',
        delete=False, newline=''
    )
    try:
        writer = csv.writer(tmp)
        writer.writerow(all_keys)
        writer.writerows(rows)
        tmp.close()
        db.load_csv(table_name, tmp.name)
        return table_name, len(rows)
    finally:
        try:
            os.unlink(tmp.name)
        except OSError:
            pass


# ═══════════════════════════════════════════════════════════════════════════
#  Pipeline: parse chained commands into a single SQL query
# ═══════════════════════════════════════════════════════════════════════════

def build_pipeline_sql(table_name, pipeline_str):
    """
    Parse a pipeline string (segments joined by =>) and build SQL.

    Example:
        "filter age > 30 => groupby city | sum salary | total => sort total desc => limit 5"
        → SELECT city, SUM(salary) AS total FROM users WHERE age > 30 GROUP BY city ORDER BY total DESC LIMIT 5
    """
    segments = [s.strip() for s in pipeline_str.split('=>')]

    plan = {
        'select': ['*'],
        'from': table_name,
        'where': [],
        'group_by': None,
        'aggregates': [],      # (func, col, alias)
        'order_by': [],        # (col, dir)
        'limit': None,
        'distinct': False,
    }

    for seg in segments:
        if not seg:
            continue
        cmd = seg.split()[0].lower()

        if cmd == 'filter':
            _apply_filter(plan, seg)
        elif cmd == 'columns':
            _apply_columns(plan, seg)
        elif cmd == 'sort':
            _apply_sort(plan, seg)
        elif cmd == 'limit':
            _apply_limit(plan, seg)
        elif cmd == 'distinct':
            _apply_distinct(plan, seg)
        elif cmd == 'count':
            _apply_count(plan)
        elif cmd == 'groupby':
            _apply_groupby(plan, seg)
        elif cmd == 'show':
            pass  # select * (default)
        elif cmd == 'head':
            m = re.match(r'^head\s*(\d*)$', seg, re.IGNORECASE)
            plan['limit'] = int(m.group(1)) if m and m.group(1) else 10
        else:
            raise ValueError(f"Unknown pipeline command: {cmd}")

    return _plan_to_sql(plan)


def _apply_filter(plan, seg):
    args = seg[len('filter'):].strip()
    parsed = parse_filter(args)
    if not parsed:
        raise ValueError("Invalid filter: " + args)
    col, op, val = parsed
    plan['where'].append(f"{col} {op} {val}")


def _apply_columns(plan, seg):
    cols_str = seg[len('columns'):].strip()
    if cols_str:
        plan['select'] = re.split(r'[,\s]+', cols_str)


def _apply_sort(plan, seg):
    m = re.match(r'^sort\s+([\w:]+)\s*(asc|desc)?$', seg, re.IGNORECASE)
    if not m:
        raise ValueError("Invalid sort: " + seg)
    col = m.group(1)
    direction = m.group(2).upper() if m.group(2) else 'ASC'
    plan['order_by'].append((col, direction))


def _apply_limit(plan, seg):
    m = re.match(r'^limit\s+(\d+)$', seg, re.IGNORECASE)
    if not m:
        raise ValueError("Invalid limit: " + seg)
    plan['limit'] = int(m.group(1))


def _apply_distinct(plan, seg):
    cols_str = seg[len('distinct'):].strip()
    plan['distinct'] = True
    if cols_str:
        plan['select'] = re.split(r'[,\s]+', cols_str)


def _apply_count(plan):
    plan['select'] = ['COUNT(*) AS total_count']
    plan['aggregates'] = []  # standalone count, no groupby needed


def _apply_groupby(plan, seg):
    """Parse groupby with pipe-separated agg pairs."""
    parts = [p.strip() for p in seg.split('|')]

    # First part: groupby col
    gm = re.match(r'^groupby\s+([\w:]+)$', parts[0], re.IGNORECASE)
    if not gm:
        raise ValueError("Invalid groupby: " + seg)
    plan['group_by'] = gm.group(1)

    # Remaining parts: agg [col] | alias pairs
    i = 1
    while i < len(parts):
        agg_part = parts[i].strip().split()
        if not agg_part:
            i += 1
            continue

        agg_func = agg_part[0].upper()
        if agg_func not in ('COUNT', 'SUM', 'AVG', 'MIN', 'MAX'):
            break

        agg_col = agg_part[1] if len(agg_part) > 1 else '*'

        # Next part is alias
        if i + 1 < len(parts):
            # Check if next part is another agg or an alias
            next_parts = parts[i + 1].strip().split()
            if next_parts and next_parts[0].upper() in ('COUNT', 'SUM', 'AVG', 'MIN', 'MAX'):
                # No alias, next is another agg
                alias = f"{agg_func.lower()}_{agg_col}"
                i += 1
            else:
                alias = parts[i + 1].strip()
                i += 2
        else:
            alias = f"{agg_func.lower()}_{agg_col}"
            i += 1

        plan['aggregates'].append((agg_func, agg_col, alias))


def _plan_to_sql(plan):
    """Convert a query plan dict into a SQL string."""
    # Build SELECT
    if plan['group_by']:
        select_parts = [plan['group_by']]
        for agg_func, agg_col, alias in plan['aggregates']:
            select_parts.append(f"{agg_func}({agg_col}) AS {alias}")
        select_str = ', '.join(select_parts)
    elif plan['select'] == ['*']:
        select_str = 'DISTINCT *' if plan['distinct'] else '*'
    else:
        prefix = 'DISTINCT ' if plan['distinct'] else ''
        select_str = prefix + ', '.join(plan['select'])

    sql = f"SELECT {select_str} FROM {plan['from']}"

    # WHERE
    if plan['where']:
        sql += " WHERE " + " AND ".join(plan['where'])

    # GROUP BY
    if plan['group_by']:
        sql += f" GROUP BY {plan['group_by']}"

    # ORDER BY
    if plan['order_by']:
        order_parts = [f"{col} {d}" for col, d in plan['order_by']]
        sql += " ORDER BY " + ", ".join(order_parts)

    # LIMIT
    if plan['limit'] is not None:
        sql += f" LIMIT {plan['limit']}"

    return sql


# ═══════════════════════════════════════════════════════════════════════════
#  Helpers
# ═══════════════════════════════════════════════════════════════════════════

def format_schema(schema):
    if not schema:
        return "  (no columns)"
    max_name = max(len(s["name"]) for s in schema)
    lines = []
    for s in schema:
        lines.append(f"  {s['name']:<{max_name}}  {s['type']}")
    return "\n".join(lines)


def parse_filter(args_str):
    m = re.match(
        r'^([\w:]+)\s*(!=|<>|<=|>=|=|<|>|like)\s*(.+)$',
        args_str.strip(), re.IGNORECASE
    )
    if not m:
        return None
    col, op, val = m.group(1), m.group(2), m.group(3).strip()
    if op in ('!=', '<>'):
        op = '!='
    if not val.startswith(("'", '"')) and not _is_number(val):
        val = f"'{val}'"
    return col, op, val


def _is_number(s):
    try:
        float(s)
        return True
    except ValueError:
        return False


def _exec_raw(db, sql):
    try:
        output = db.execute_raw(sql)
        print(output)
    except Exception as e:
        print(f"  Error: {e}")


def _parse_values(s):
    values = []
    current = ""
    in_quote = None
    for ch in s:
        if in_quote:
            if ch == in_quote:
                in_quote = None
            else:
                current += ch
        elif ch in ('"', "'"):
            in_quote = ch
        elif ch in (',', ' ', '\t'):
            if current:
                values.append(current)
                current = ""
        else:
            current += ch
    if current:
        values.append(current)
    return values


def _save_to_file(rows, filepath, table_name):
    ext = Path(filepath).suffix.lower()
    if ext == ".json":
        import json
        with open(filepath, 'w') as f:
            json.dump(rows, f, indent=2, default=str)
    else:
        if not rows:
            with open(filepath, 'w') as f:
                f.write("")
            return
        headers = list(rows[0].keys())
        with open(filepath, 'w') as f:
            f.write(",".join(headers) + "\n")
            for row in rows:
                vals = []
                for h in headers:
                    v = str(row.get(h, ""))
                    if "," in v or '"' in v or "\n" in v:
                        v = '"' + v.replace('"', '""') + '"'
                    vals.append(v)
                f.write(",".join(vals) + "\n")


# ═══════════════════════════════════════════════════════════════════════════
#  REPL main loop
# ═══════════════════════════════════════════════════════════════════════════

# Commands that are NOT pipeline-able (handled before pipeline parsing)
SPECIAL_COMMANDS = {
    'load', 'tables', 'use', 'schema', 'help',
    'exit', 'quit', '.quit', '\\q',
    'insert', 'delete', 'save', 'sql'
}


def main():
    """Entry point for the pcsql REPL."""
    _setup_readline()
    db = Database()
    active_table = None

    print(BANNER)

    # Load files from command line args
    for arg in sys.argv[1:]:
        if os.path.isfile(arg):
            try:
                db.load(arg)
                name = Path(arg).stem
                active_table = name
                print(f"  Loaded: {name} ({arg})")
            except Exception as e:
                print(f"  Error loading {arg}: {e}")

    while True:
        prompt = f"pcsql({active_table})> " if active_table else "pcsql> "
        try:
            line = input(prompt).strip()
        except (EOFError, KeyboardInterrupt):
            print("\nBye!")
            break

        if not line:
            continue

        try:
            cmd = line.split()[0].lower()
        except Exception as e:
            print(f"  Error: {e}")
            continue

        # ── exit ─────────────────────────────────────────────────────
        if cmd in ("exit", "quit", ".quit", "\\q"):
            print("Bye!")
            break

        # ── help ─────────────────────────────────────────────────────
        if cmd == "help":
            print(HELP_TEXT)
            continue

        # ── load ─────────────────────────────────────────────────────
        if cmd == "load":
            load_match = re.match(r'^load\s+["\']?(.+?)["\']?\s*$', line, re.IGNORECASE)
            if not load_match:
                print("  Usage: load \"filepath\"")
                continue
            filepath = os.path.expanduser(load_match.group(1).strip())

            # Check for YYYYMMDD pattern → multi-file load
            glob_path, is_multi = _detect_date_pattern(filepath)
            if is_multi:
                try:
                    # Derive table name: remove the YYYYMMDD part
                    base = os.path.basename(filepath)
                    stem = Path(base).stem
                    table_name = re.sub(r'_?YYYYMMDD_?', '', stem).strip('_') or 'data'
                    table_name = table_name.replace(' ', '_')

                    name, file_count, row_count = _load_multi_files(db, glob_path, table_name)
                    active_table = name
                    schema = db.get_table_schema(name)
                    print(f"  ✓ Loaded {file_count} files → table '{name}' ({len(schema)} columns, {row_count} rows)")
                    print(f"  Active table: {name}")
                except Exception as e:
                    print(f"  Error: {e}")
                continue

            # Regular single-file load
            if not os.path.isfile(filepath):
                print(f"  Error: file not found: {filepath}")
                continue
            try:
                db.load(filepath)
                name = Path(filepath).stem
                active_table = name
                schema = db.get_table_schema(name)
                rows_info = ""
                try:
                    result = db.execute(f"SELECT COUNT(*) AS cnt FROM {name}")
                    if result:
                        rows_info = f", {result[0]['cnt']} rows"
                except Exception:
                    pass
                print(f"  ✓ Loaded table '{name}' ({len(schema)} columns{rows_info})")
                print(f"  Active table: {name}")
            except Exception as e:
                print(f"  Error: {e}")
            continue

        # ── tables ───────────────────────────────────────────────────
        if cmd == "tables":
            tables = db.list_tables()
            if not tables:
                print("  (no tables loaded)")
            else:
                print("  Tables:")
                for t in tables:
                    marker = " ←" if t == active_table else ""
                    print(f"    • {t}{marker}")
            continue

        # ── use ──────────────────────────────────────────────────────
        if cmd == "use":
            m = re.match(r'^use\s+(\w+)$', line, re.IGNORECASE)
            if not m:
                print("  Usage: use <table_name>")
                continue
            name = m.group(1)
            if not db.has_table(name):
                print(f"  Error: table '{name}' not found")
                continue
            active_table = name
            print(f"  Active table: {name}")
            continue

        # ── schema ───────────────────────────────────────────────────
        if cmd == "schema":
            m = re.match(r'^schema\s*(\w*)$', line, re.IGNORECASE)
            tname = m.group(1) if m and m.group(1) else active_table
            if not tname:
                print("  No active table. Use: schema <table> or load a file first.")
                continue
            try:
                schema = db.get_table_schema(tname)
                print(f"  Table: {tname}")
                print(format_schema(schema))
            except Exception as e:
                print(f"  Error: {e}")
            continue

        # ── Everything below requires an active table ────────────────
        if not active_table and cmd not in ("sql", "fetch"):
            print("  No active table. Load a file first: load \"filepath\"")
            continue

        # ── insert ───────────────────────────────────────────────────
        if cmd == "insert":
            vals_str = line[len("insert"):].strip()
            if not vals_str:
                print("  Usage: insert val1, val2, ...")
                continue
            vals = _parse_values(vals_str)
            sql_vals = ", ".join(f"'{v}'" for v in vals)
            _exec_raw(db, f"INSERT INTO {active_table} VALUES ({sql_vals})")
            continue

        # ── delete ───────────────────────────────────────────────────
        if cmd == "delete":
            args_str = line[len("delete"):].strip()
            if not args_str:
                print("  Usage: delete col > value")
                continue
            parsed = parse_filter(args_str)
            if not parsed:
                print("  Usage: delete col > value")
                continue
            col, op, val = parsed
            _exec_raw(db, f"DELETE FROM {active_table} WHERE {col} {op} {val}")
            continue

        # ── save ─────────────────────────────────────────────────────
        if cmd == "save":
            save_match = re.match(r'^save\s+["\']?(.+?)["\']?\s*$', line, re.IGNORECASE)
            if not save_match:
                print('  Usage: save "filepath.csv"')
                continue
            filepath = os.path.expanduser(save_match.group(1).strip())
            try:
                result = db.execute(f"SELECT * FROM {active_table}")
                _save_to_file(result, filepath, active_table)
                print(f"  ✓ Saved {len(result)} rows to {filepath}")
            except Exception as e:
                print(f"  Error: {e}")
            continue

        # ── sql (raw passthrough) ────────────────────────────────────
        if cmd == "sql":
            raw_sql = line[len("sql"):].strip()
            if not raw_sql:
                print("  Usage: sql <SQL query>")
                continue
            _exec_raw(db, raw_sql)
            continue

        # ── fetch ────────────────────────────────────────────────────
        if cmd == "fetch":
            try:
                fetched_name = _handle_fetch(db, line)
                if fetched_name:
                    active_table = fetched_name
            except Exception as e:
                print(f"  Error: {e}")
            continue

        # ── Pipeline: everything else goes through the pipeline ──────
        try:
            sql = build_pipeline_sql(active_table, line)
            _exec_raw(db, sql)
        except Exception as e:
            print(f"  Error: {e}")


def _handle_fetch(db, line):
    """Parse and execute a fetch command."""
    # Parse: fetch "URL" as table_name [--path x.y] [--header Key:Value]
    m = re.match(
        r'^fetch\s+["\']?(.+?)["\']?\s+as\s+(\w+)(.*)$',
        line, re.IGNORECASE
    )
    if not m:
        print('  Usage: fetch "URL" as <table_name>')
        print('  Options: --path data.results  --header Authorization:Bearer xxx')
        return None

    url = m.group(1).strip()
    table_name = m.group(2).strip()
    rest = m.group(3).strip()

    # Parse options
    json_path = None
    headers = {}

    path_match = re.search(r'--path\s+(\S+)', rest)
    if path_match:
        json_path = path_match.group(1)

    for hm in re.finditer(r'--header\s+(\S+?):(\S+)', rest):
        headers[hm.group(1)] = hm.group(2)

    print(f"  Fetching {url} ...")
    name, row_count = _fetch_api(db, url, table_name, json_path, headers or None)
    schema = db.get_table_schema(name)
    print(f"  ✓ Fetched → table '{name}' ({len(schema)} columns, {row_count} rows)")
    print(f"  Active table: {name}")
    return name


if __name__ == "__main__":
    main()
