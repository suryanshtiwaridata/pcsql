"""Tests for pcsql — SQL on files."""

import os
import pytest

# The native module must be built first: pip install -e .
from pcsql._pcsql import Database


DATA_DIR = os.path.join(os.path.dirname(__file__), "data")
CSV_PATH = os.path.join(DATA_DIR, "users.csv")
JSON_PATH = os.path.join(DATA_DIR, "products.json")


@pytest.fixture
def db():
    """Create a Database pre-loaded with test data."""
    d = Database()
    d.load(CSV_PATH)
    d.load(JSON_PATH)
    return d


# ── Loading ──────────────────────────────────────────────────────────────────

class TestLoading:
    def test_list_tables(self, db):
        tables = db.list_tables()
        assert "users" in tables
        assert "products" in tables

    def test_csv_schema(self, db):
        schema = db.get_table_schema("users")
        names = [s["name"] for s in schema]
        assert names == ["name", "age", "city", "salary"]

    def test_json_schema(self, db):
        schema = db.get_table_schema("products")
        names = [s["name"] for s in schema]
        assert "id" in names
        assert "name" in names
        assert "price" in names

    def test_load_nonexistent(self):
        d = Database()
        with pytest.raises(RuntimeError, match="not found"):
            d.load("/nonexistent/file.csv")

    def test_has_table(self, db):
        assert db.has_table("users")
        assert not db.has_table("nonexistent")


# ── SELECT ───────────────────────────────────────────────────────────────────

class TestSelect:
    def test_select_star(self, db):
        rows = db.execute("SELECT * FROM users")
        assert len(rows) == 7
        assert "name" in rows[0]
        assert "age" in rows[0]

    def test_select_columns(self, db):
        rows = db.execute("SELECT name, age FROM users")
        assert len(rows) == 7
        assert set(rows[0].keys()) == {"name", "age"}

    def test_select_where_gt(self, db):
        rows = db.execute("SELECT name, age FROM users WHERE age > 30")
        names = [r["name"] for r in rows]
        assert "Charlie" in names
        assert "Eve" in names
        assert "Frank" in names
        assert "Alice" not in names  # age = 30, not > 30

    def test_select_where_eq(self, db):
        rows = db.execute("SELECT * FROM users WHERE city = 'New York'")
        assert len(rows) == 3

    def test_select_where_and(self, db):
        rows = db.execute("SELECT name FROM users WHERE age > 25 AND city = 'New York'")
        names = [r["name"] for r in rows]
        assert "Alice" in names
        assert "Charlie" in names

    def test_select_where_or(self, db):
        rows = db.execute("SELECT name FROM users WHERE age < 26 OR age > 38")
        names = [r["name"] for r in rows]
        assert "Bob" in names
        assert "Frank" in names

    def test_select_order_by_asc(self, db):
        rows = db.execute("SELECT name, age FROM users ORDER BY age ASC")
        ages = [r["age"] for r in rows]
        assert ages == sorted(ages)

    def test_select_order_by_desc(self, db):
        rows = db.execute("SELECT name, salary FROM users ORDER BY salary DESC")
        salaries = [r["salary"] for r in rows]
        assert salaries == sorted(salaries, reverse=True)

    def test_select_limit(self, db):
        rows = db.execute("SELECT * FROM users LIMIT 3")
        assert len(rows) == 3

    def test_select_order_limit(self, db):
        rows = db.execute("SELECT name, salary FROM users ORDER BY salary DESC LIMIT 2")
        assert len(rows) == 2
        assert rows[0]["name"] == "Frank"

    def test_select_json(self, db):
        rows = db.execute("SELECT name, price FROM products WHERE price > 200")
        assert len(rows) >= 3  # Laptop, Desk Chair, Monitor

    def test_select_like(self, db):
        rows = db.execute("SELECT name FROM products WHERE name LIKE 'Lap%'")
        assert len(rows) == 1
        assert rows[0]["name"] == "Laptop"


# ── Aggregates ───────────────────────────────────────────────────────────────

class TestAggregates:
    def test_count_star(self, db):
        rows = db.execute("SELECT COUNT(*) as total FROM users")
        assert rows[0]["total"] == 7

    def test_count_with_where(self, db):
        rows = db.execute("SELECT COUNT(*) as cnt FROM users WHERE city = 'New York'")
        assert rows[0]["cnt"] == 3

    def test_sum(self, db):
        rows = db.execute("SELECT SUM(salary) as total_salary FROM users")
        assert rows[0]["total_salary"] == 590000

    def test_avg(self, db):
        rows = db.execute("SELECT AVG(age) as avg_age FROM users")
        avg = rows[0]["avg_age"]
        assert abs(avg - 31.0) < 0.1  # (30+25+35+28+32+40+27)/7

    def test_min_max(self, db):
        rows = db.execute("SELECT MIN(salary) as mn, MAX(salary) as mx FROM users")
        assert rows[0]["mn"] == 65000
        assert rows[0]["mx"] == 110000


# ── GROUP BY ─────────────────────────────────────────────────────────────────

class TestGroupBy:
    def test_group_by_count(self, db):
        rows = db.execute("SELECT city, COUNT(*) as cnt FROM users GROUP BY city")
        city_counts = {r["city"]: r["cnt"] for r in rows}
        assert city_counts["New York"] == 3
        assert city_counts["San Francisco"] == 2
        assert city_counts["Chicago"] == 2

    def test_group_by_avg(self, db):
        rows = db.execute("SELECT city, AVG(salary) as avg_sal FROM users GROUP BY city")
        assert len(rows) == 3  # 3 cities


# ── INSERT ───────────────────────────────────────────────────────────────────

class TestInsert:
    def test_insert(self, db):
        db.execute("INSERT INTO users VALUES ('Zara', '22', 'Boston', '55000')")
        rows = db.execute("SELECT * FROM users WHERE name = 'Zara'")
        assert len(rows) == 1
        assert rows[0]["city"] == "Boston"


# ── DELETE ───────────────────────────────────────────────────────────────────

class TestDelete:
    def test_delete_where(self, db):
        initial = db.execute("SELECT COUNT(*) as cnt FROM users")
        db.execute("DELETE FROM users WHERE name = 'Alice'")
        after = db.execute("SELECT COUNT(*) as cnt FROM users")
        assert after[0]["cnt"] == initial[0]["cnt"] - 1


# ── Error handling ───────────────────────────────────────────────────────────

class TestErrors:
    def test_bad_table(self, db):
        with pytest.raises(RuntimeError, match="Table not found"):
            db.execute("SELECT * FROM nonexistent")

    def test_bad_column(self, db):
        with pytest.raises(RuntimeError, match="Column not found"):
            db.execute("SELECT nonexistent FROM users")

    def test_malformed_sql(self, db):
        with pytest.raises(RuntimeError):
            db.execute("SELCT * FORM users")
