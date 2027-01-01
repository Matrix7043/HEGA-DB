# Plaintext query engine — interface

The written contract of the engine. Code must match this document; when they
disagree, one of them is a bug. To run the service, see the
[runbook](runbook.md).

## Types

### Cell values

Every cell holds exactly one `Value`
(`include/hegadb/plaintext_query_engine/Value.h`):

```cpp
using Value = std::variant<std::monostate, std::int64_t, std::string, bool, double>;
bool isNull(Value const& value) noexcept;
```

`std::monostate` is **NULL**, a missing value (step 8, see [NULL](#null)). It
comes first, so a default-constructed `Value {}` is NULL, never a silent `0`.

`typeOf(value)` reports its type as the engine's own `hegadb::plaintext::DataType`
(`DataType.h`). That enum is independent of the project's `hegadb::types::DataType`:
the engine depends on no other HEGA-DB module.

| C++ alternative | `DataType` | Range / meaning |
| --- | --- | --- |
| `std::int64_t` | `Integer` | −2^63 … 2^63 − 1, exact |
| `std::string` | `String` | bytes, compared case-sensitively |
| `bool` | `Boolean` | `true` / `false` |
| `double` | `Float` | IEEE 754 double, incl. `inf`, `-inf`, `NaN` |
| `std::monostate` | `Null` | NULL, a missing value. `Null` is a type of **values** only, never of a column (below) |

`isNumeric(value)` is true for `Integer` and `Float` only. A `String` that looks
like a number (`'42'`) is **not** numeric: the engine never parses strings.

### Comparison operators

The engine defines its own `enum class ComparisonOp` (`Expr.h`, step 5), with
the same enumerator names as the project's `hegadb::operations::ComparisonOp`.
Like `DataType`, it doesn't use the project's enum, so the engine depends on no
other module:

| SQL | `ComparisonOp` |
| --- | --- |
| `=` | `EQ` |
| `!=` | `NEQ` |
| `<` | `LT` |
| `>` | `GT` |
| `<=` | `LTE` |
| `>=` | `GTE` |

### Which comparisons are allowed

Rows are the left operand, columns the right. "type error" means the evaluator
(step 5) rejects the comparison with a `TypeMismatch` status (see
[Errors](#errors)). It never converts one side to make it fit.

| | Integer | Float | String | Boolean |
| --- | --- | --- | --- | --- |
| **Integer** | all six, exact (rule 1) | all six, as double (rule 2) | type error (rule 4) | type error (rule 5) |
| **Float** | all six, as double (rule 2) | all six (rules 6, 7) | type error (rule 4) | type error (rule 5) |
| **String** | type error (rule 4) | type error (rule 4) | all six (rule 3) | type error (rule 5) |
| **Boolean** | type error (rule 5) | type error (rule 5) | type error (rule 5) | `=` and `!=` only (rule 5) |

### The rules

**Rule 1 — Integer with Integer: exact.**
Two Integers are compared as `std::int64_t`, with no conversion. Every value
in range compares correctly.

| Expression | Result |
| --- | --- |
| `9007199254740993 = 9007199254740992` | `false` |
| `-5 < 3` | `true` |

**Rule 2 — Integer with Float: both compared as double.**
The Integer side is converted with `numericAsDouble`, the single place this
conversion happens, and the two doubles are compared.

| Expression | Result |
| --- | --- |
| `1 = 1.0` | `true` |
| `2 < 2.5` | `true` |
| `9007199254740993 = 9007199254740992.0` | **`true`** (see caveat) |

> **Caveat (learncpp 10.3):** a `double` has 53 bits of precision. Integers
> with magnitude above 2^53 (9 007 199 254 740 992) can't all be represented,
> and are rounded to the nearest one that can. So two different Integers can
> compare equal to the same Float, as in the last row. Rule 1 doesn't have this
> problem: it only affects mixed comparisons.

**Rule 3 — String with String: byte-wise.**
`=` and `!=` compare every byte, so they are case-sensitive and don't trim
spaces. Ordering is lexicographic by byte value (what `std::string::compare`
does). That is *not* alphabetical order for non-ASCII text or for mixed case.
*(The plan doesn't specify String ordering. This is the decision made in
step 2; step 5 implements it.)*

| Expression | Result |
| --- | --- |
| `'abc' = 'abc'` | `true` |
| `'abc' = 'ABC'` | `false` |
| `'abc' = 'abc '` | `false` |
| `'B' < 'a'` | `true` (`'B'` is byte 66, `'a'` is 97) |

**Rule 4 — String with a number: type error.**
No implicit parsing in either direction, even when the text is a valid number.

| Expression | Result |
| --- | --- |
| `'42' = 42` | type error |
| `'1.5' < 2.0` | type error |

**Rule 5 — Boolean: only `=` and `!=`, only with Boolean.**
Booleans have no order, so `<`, `>`, `<=`, `>=` are type errors even between
two Booleans. A Boolean compared with any other type is a type error. In
particular, `true` is **not** `1`.

| Expression | Result |
| --- | --- |
| `true = true` | `true` |
| `true != false` | `true` |
| `false < true` | type error |
| `true = 1` | type error |

**Rule 6 — Float equality is exact.**
`=` and `!=` on Floats compare the exact stored values. There is no tolerance
("epsilon").

> **Caveat (learncpp 6.7):** most decimal fractions can't be stored exactly in
> binary. `0.1`, `0.2` and `0.3` are each stored as the nearest double, and the
> rounding errors don't cancel out. So results that are "obviously" equal on
> paper can differ in the last bit. Prefer `<` / `>` ranges over `=` when
> filtering on computed Floats.

| Expression | Result |
| --- | --- |
| `0.5 = 0.5` | `true` (0.5 is exact in binary) |
| `0.1 + 0.2 = 0.3` | **`false`** |
| `-0.0 = 0.0` | `true` (IEEE 754: the two zeros are equal) |

**Rule 7 — NaN is not equal to anything, including itself.**
The engine follows IEEE 754: any comparison involving `NaN` is `false`, except
`!=`, which is `true`. This is what C++ `==` does on doubles, so the evaluator
needs no special case. It also means a filter like `WHERE x = x` drops rows
where `x` is `NaN`.

| Expression | Result |
| --- | --- |
| `NaN = NaN` | `false` |
| `NaN != NaN` | `true` |
| `NaN < 1.0` | `false` |
| `NaN >= 1.0` | `false` |

### Text form (`toString`)

For **test messages only**. It is never written to logs, because a cell can
hold private data. Every type prints differently, so a failing test shows
*which type* a value had:

| Type | Format | Examples |
| --- | --- | --- |
| Integer | plain decimal | `42`, `-7`, `-9223372036854775808` |
| String | single quotes, no escaping | `'abc'`, `''`, `'it's'` |
| Boolean | lower-case word | `true`, `false` |
| Float | shortest text that reads back as the same double; `.0` added if it would otherwise look like an Integer | `2.5`, `1.0`, `-0.0`, `1e+300`, `inf`, `-inf` |
| Float NaN | always `nan`; the sign of a NaN carries no meaning, so it is dropped | `nan` |
| NULL | the word, unquoted | `NULL` (a String `'NULL'` prints with quotes, so the two never look alike) |

## Errors

### Convention

The engine has **one** way to report a failure: the function's return value.

| Kind of problem | How it's reported | Example |
| --- | --- | --- |
| Something a caller can cause and must handle (bad input, missing column, duplicate name, wrong types) | Return a non-OK `Status`, or a `Result<T>` holding one | `addColumn({"", …})` → `InvalidArgument` |
| A programming mistake: a documented precondition was broken | `assert`, which stops the program in debug builds | `schema.column(99)` on a 3-column schema |

- Functions that can fail but produce nothing return `Status`. Functions that
  produce a value return `Result<T>` (`Result.h`).
- **The engine does not throw.** Nothing in the engine's own code uses
  `throw`, and callers don't need `try`/`catch` to use it.
- A precondition violation is not a `Status`. The caller didn't make a
  recoverable mistake, the code is wrong. Preconditions are written in the
  header next to the function (for example `Schema::column`,
  `Result::value`, `numericAsDouble`).

### Status

A `Status` is a `StatusCode` plus a message (`Status.h`).

- A default-constructed `Status` is OK, with an empty message.
- `ok()` is true exactly when `code() == StatusCode::Ok`. The message plays no
  part in that.
- Errors are built with the named factories (`Status::notFound(msg)`, …), one
  per code.

### Status codes

| Code | Meaning | Returned by (so far) | On the wire ([`EngineStatusCode`](#statuses-on-the-wire)) |
| --- | --- | --- | --- |
| `Ok` | Success | every fallible function | `Ok` |
| `InvalidArgument` | An argument is malformed on its own, whatever the engine's state | `Schema::addColumn`: empty column name. `Table::appendRow`: wrong arity. `evaluate`: malformed expression tree. Operators: batch size 0, a mask too short for the rows, an empty projection list, `*` mixed with names, a missing child, an empty join qualifier. `validate(Plan)`: see [its rules](#validate). `executeStreaming`: an empty sink | `InvalidArgument` |
| `NotFound` | Something referred to by name doesn't exist | `Table::column`, and so `evaluate`: unknown column. `ProjectionOperator::open`: unknown projected column. `HashJoinOperator::open`: unknown key column. `validate(Plan)`: an unknown table or column. (`Schema::indexOf` returns `std::optional` instead, see [Schema](#schema)) | `NotFound` |
| `AlreadyExists` | Creating something whose name is already taken | `Schema::addColumn`: duplicate column name, and so `ProjectionOperator::open` and `validate(Plan)`: the same column projected twice, and `HashJoinOperator::open`: the same qualifier on both sides | `AlreadyExists` |
| `TypeMismatch` | A value's type isn't allowed where it's used: operands that can't be compared (the "type error" cells in [Types](#which-comparisons-are-allowed)), a value of the wrong type for a column, or NULL in a NOT NULL column | `evaluate`, `Column::append`, `Table::appendRow`, `HashJoinOperator::open` and `validate(Plan)` (key types differ, or a Float key) | `TypeMismatch` |
| `ResourceExhausted` | A size or memory limit would be exceeded | Every cap in [Limits](#limits-and-timeouts): input, result, concurrent queries, memory budget | `ResourceExhausted` |
| `DeadlineExceeded` | An operation ran out of time | Every operator's `next()`, once the query's [deadline](#deadline) has passed | `DeadlineExceeded` |
| `Internal` | A bug in the engine, caught at run time instead of crashing | `Result<T>`: built from an OK `Status` (release builds only; debug builds assert) | `Internal` |

### Messages

Messages are for **developers** reading test output and logs. End users
never see them.

- **State the fact, not an instruction.** `column name must not be empty`, not
  "Please enter a valid column name".
- **Quote names in single quotes**, so empty strings and spaces are visible:
  `column 'name' already exists`.
- **Never put cell values in a message.** A message may be logged, and a cell
  can hold private data. This is the same reason `toString` is for tests only.
  Names (of columns and tables) are fine; values are not.
- Start with a lower-case letter and don't end with a full stop, so a caller
  can wrap the message ("adding column failed: column 'id' already exists").

### Result&lt;T&gt;

`Result<T>` holds **either** a `T` **or** a non-OK `Status`. Never both,
never neither.

| Built from | `ok()` | `value()` | `status()` |
| --- | --- | --- | --- |
| a `T` | `true` | the value | an OK `Status` |
| a non-OK `Status` | `false` | precondition broken (asserts) | that `Status` |
| an OK `Status` | `false` | precondition broken (asserts) | `Internal`. Debug builds assert before getting here: building a `Result` from an OK `Status` is a bug |

Both constructors are implicit, so a function returning `Result<T>` can write
`return value;` or `return Status::notFound("…");`. `Result<Status>` doesn't
compile: return plain `Status` instead.

## Schema

A `Schema` is the ordered list of a table's columns (`Schema.h`). Each column
is a `ColumnDef`:

```cpp
struct ColumnDef {
    std::string name;
    DataType type;
    bool nullable = true;   // step 8: may the column hold NULL?
};
```

`nullable` defaults to `true`, as in main's grammar: a column is nullable
unless it is declared `NOT NULL`. It mirrors `CatalogColumn::nullable` in
main's transport types. `{ "id", DataType::Integer }` is nullable;
`{ "id", DataType::Integer, false }` is NOT NULL.

### Rules

| Rule | Behaviour |
| --- | --- |
| Order | Columns keep the order they were added in. `column(i)` is the i-th column added, counting from 0 |
| Unique names | No two columns share a name. `addColumn` with a taken name returns `AlreadyExists` |
| Non-empty names | `addColumn` with an empty name returns `InvalidArgument` |
| No `Null` columns | `addColumn` with type `DataType::Null` returns `InvalidArgument` (step 8) |
| Failed add | Changes nothing. The schema is exactly as it was before the call |
| Case | **Case-sensitive**: `name`, `Name` and `NAME` are three different columns |
| Lookup | `indexOf(name)` returns the column's position, or `std::nullopt` when there is no such column. It never returns a magic value such as `-1` |
| Access | `column(i)` requires `i < size()` (precondition, asserted) |
| Copies | A copied `Schema` is independent: adding a column to the copy doesn't change the original |

The column list is private, so `addColumn` is the only way in. That's what
guarantees the rules above can't be broken from outside.

### Why case-sensitive

In step 8, the engine's `Schema` is checked against the catalog's
`hegadb::catalog::TableSchema`. Its `findColumn` compares names with `==`
(exact), and nothing in the client changes the case of column names. Only SQL
*keywords* are case-insensitive in the grammar. If the engine ignored case and
the catalog didn't, the two would disagree about whether a column exists. So
the engine matches exactly, like the catalog.

### Examples

Starting from a schema with `id` (Integer), `name` (String), `grade` (Float):

| Call | Result | Schema afterwards |
| --- | --- | --- |
| `indexOf("name")` | `1` | unchanged |
| `indexOf("age")` | `std::nullopt` | unchanged |
| `indexOf("NAME")` | `std::nullopt` | unchanged |
| `addColumn({"age", Integer})` | OK | 4 columns, `age` at position 3 |
| `addColumn({"name", Integer})` | `AlreadyExists`: `column 'name' already exists` | unchanged; `name` is still a String |
| `addColumn({"Name", String})` | OK | 4 columns, `Name` at position 3 |
| `addColumn({"", Integer})` | `InvalidArgument`: `column name must not be empty` | unchanged |
| `column(3)` | precondition broken (asserts) | n/a |

## Columns and tables

The engine stores tables **by column**: each column is its own
`std::vector<Value>`, instead of one vector of rows. A filter or comparison
touches one column at a time, and reads it as one contiguous array.

### Column

A `Column` (`Column.h`) is a `DataType`, a nullable flag, and the values of
one column, in row order. Every value has that type, or is NULL.

| Member | Behaviour |
| --- | --- |
| `explicit Column(DataType type, bool nullable = true)` | An empty column of `type`, nullable unless told otherwise |
| `type()` | The column's type, fixed at construction |
| `nullable()` | Whether the column accepts NULL, fixed at construction |
| `append(Value value)` | Adds `value` at the end. NULL: stored if `nullable()`, else `TypeMismatch`. Any other value: `TypeMismatch` if `typeOf(value) != type()`. On error nothing is stored |
| `size()` | Number of values |
| `at(i)` | The i-th value. Precondition `i < size()` (asserted) |
| `values()` | All values, read-only, in row order |

- **No conversions.** An Integer is rejected by a Float column, even though
  it "fits" in a double (same rule as [Types](#types)).
- The values are private, so `append`'s type check can't be bypassed.
- **Reference invalidation.** `at(i)` and `values()` return references into
  the column's vector. `append` may reallocate that vector, and then **every
  earlier reference is dangling**. Don't hold a reference across an `append`.
  Copy the `Value`, or look it up again afterwards.

### Table

A `Table` (`Table.h`) is a name, a `Schema`, and one `Column` per schema
column, all the same length.

| Member | Behaviour |
| --- | --- |
| `Table(std::string name, Schema schema)` | One empty `Column` per schema column, with that column's type and nullable flag. The schema is fixed from then on |
| `name()`, `schema()` | Read-only |
| `rowCount()` | Number of rows (0 for a table without columns) |
| `appendRow(row)` | Adds one value per column; see the rules below |
| `column(name)` | `Result<Column const*>`: the column, or `NotFound` naming it. Case-sensitive, like `Schema::indexOf` |
| `row(i)` | Row i as a `Row` (one `Value` per column, in schema order), returned by value. Precondition `i < rowCount()` (asserted). Added in step 6 |

**`appendRow` rules**, checked in this order:

| Check | Failure |
| --- | --- |
| The table has at least one column | `InvalidArgument`: a table without columns can't hold rows |
| `row.size()` equals the number of columns | `InvalidArgument` (wrong arity) |
| Every `row[i]` fits column i: NULL in a nullable column, or a value of the column's type | `TypeMismatch`, naming the first bad column. The message never contains the value |

**All or nothing.** Every check runs before anything is appended. A rejected
row changes no column, so the invariant always holds:

> **Invariant:** every column of a table has exactly `rowCount()` values.

**Value semantics.** Tables are returned by value. Returning a local `Table`
from a function moves it (learncpp 16.5): its vectors are handed over, not
copied value by value. A copied `Table` is independent of the original.

**Pointer lifetime.** The `Column const*` from `column(name)` points into the
table. It stays valid while the table exists, including across `appendRow`
(which changes columns' contents, not where the columns are), but **not**
after the table is destroyed or moved from.

## NULL

*(Step 8.)* NULL is a **missing value**: not 0, not `''`, not `false`.

### Where NULL can be

- A cell of a **nullable** column (`ColumnDef::nullable`, default `true`).
  `Column::append` and `Table::appendRow` reject NULL in a NOT NULL column
  with `TypeMismatch`, naming the column.
- A **literal**: `lit(Value { std::monostate {} })`.

NULL fits a nullable column of **any** type. `typeOf(NULL)` is `DataType::Null`, but
`Null` is never a column's type: `Schema::addColumn` rejects it with
`InvalidArgument`. A column holds values of one real type, some of them
missing, never "only NULLs".

### Comparisons with NULL are unknown

If either side of a comparison is NULL in a row, the comparison is
**unknown** for that row, whatever the operator. That includes `=`:
`age = NULL` is unknown for **every** row, even the rows whose age is NULL.
(Finding NULLs needs `IS NULL`, which is not in the engine yet.)

**A NULL literal is not type-checked.** `isComparable` is never asked about it, so it fits any column
and any operator (even `active < NULL` on a Boolean column), and the
comparison is unknown for every row. Errors that don't depend on types still
come first: an unknown column next to a NULL literal is `NotFound`, and a
bare NULL literal is still not a predicate (`InvalidArgument`).

The type check of a comparison between non-NULL operands is unchanged, and
still uses the schema: a column that holds NULLs has the same type as before.

### Three-valued logic

T = TRUE, F = FALSE, U = unknown.

| AND | T | F | U |
| --- | --- | --- | --- |
| **T** | T | F | U |
| **F** | F | F | F |
| **U** | U | F | U |

| OR | T | F | U |
| --- | --- | --- | --- |
| **T** | T | T | T |
| **F** | T | F | U |
| **U** | T | U | U |

| NOT | |
| --- | --- |
| T | F |
| F | T |
| U | U |

FALSE wins an AND and TRUE wins an OR, even against unknown; otherwise
unknown spreads. NOT doesn't turn unknown into anything.

**Only TRUE passes.** `evaluate` returns 1 for TRUE rows and 0 for FALSE and
unknown rows. So for a row whose age is NULL, `age > 30` and
`NOT (age > 30)` **both** exclude it, and `age > 30 OR age <= 30` is not
always true. That is why the evaluator must keep "unknown" until the end:
NOT of a mask that already turned unknown into 0 would wrongly pass those
rows.

The `people` fixture in `tests/plaintext_query_engine/fixtures.h` lists the
expected answers.

### NULL in the operators

- **Scan, filter, projection, execute** copy NULLs like any other value.
  A projection's and a join's output schema keep each column's `nullable`
  flag.
- **Hash join:** a NULL key never matches, not even another NULL key. Rows
  whose key is NULL are left out of the build side's hash table and skipped
  on the probe side. NULLs in other columns are copied through.
- **Mask filter (mode 2):** unchanged. A decrypted mask is already 0/1 per
  row.

### NULL as a C++ value

`Value`'s `operator==` (from `std::variant`) says two NULLs are equal. That
is about **storage** (tests comparing cells, copying rows), not SQL. Inside a
query, NULL = NULL is unknown. The engine's comparisons handle NULL before
they ever call `==`.

## Masks

A `Mask` (`Mask.h`) holds one flag per row: which rows pass a filter.

```cpp
using Mask = std::vector<std::uint8_t>;
```

One **byte** per row, not `std::vector<bool>`. `vector<bool>` packs flags into
bits, and its `operator[]` returns a proxy object instead of a `bool&`
(learncpp 16.12). Masks are produced by the evaluator, supplied by the glue
code from decrypted server masks, and consumed by Filter.

| Function | Result |
| --- | --- |
| `countSet(m)` | Number of set rows |
| `andMasks(a, b)` | Row i set when both `a[i]` and `b[i]` are set |
| `orMasks(a, b)` | Row i set when `a[i]` or `b[i]` is set |
| `notMask(m)` | Row i set when `m[i]` is not set |

- **Set means non-zero.** Masks decrypted from the server aren't guaranteed to
  be exactly 0/1, so any non-zero byte counts as set. Every function **outputs**
  only 0 and 1.
- `andMasks` and `orMasks` require masks of equal length (precondition,
  asserted). The inputs are never modified: each function returns a new mask.

## Expressions

A WHERE clause is held in memory as a tree of `Expr` nodes (`Expr.h`), and
`evaluate` (`Evaluate.h`) turns that tree plus a table into a [Mask](#masks).
The planner (step 8) builds trees; the Filter operator evaluates them, one
batch at a time.

### Nodes

```cpp
enum class ComparisonOp { EQ, NEQ, LT, GT, LTE, GTE };
enum class LogicalOp { And, Or };

struct ColumnRef  { std::optional<std::string> table; std::string name; };
struct Literal    { Value value; };
struct Comparison { ComparisonOp op; std::unique_ptr<Expr> left; std::unique_ptr<Expr> right; };
struct Logical    { LogicalOp op;    std::unique_ptr<Expr> left; std::unique_ptr<Expr> right; };
struct Not        { std::unique_ptr<Expr> child; };

struct Expr { std::variant<ColumnRef, Literal, Comparison, Logical, Not> node; };
```

| Node | Kind | Meaning |
| --- | --- | --- |
| `ColumnRef` | operand | A column of the table. `table` is empty for `age`, set for `employees.age` |
| `Literal` | operand | A constant, the same for every row |
| `Comparison` | predicate | `left op right`. Both sides must be **operands** |
| `Logical` | predicate | `left AND right` / `left OR right`. Both sides must be **predicates** |
| `Not` | predicate | `NOT child`. The child must be a **predicate** |

- **Ownership.** A node owns its children through `std::unique_ptr`: the
  whole tree is freed when its root goes. `Expr` is **move-only**. Moving a
  tree moves the root's pointers; no child is copied.
- `toString(ComparisonOp)` gives the SQL symbol (`=`, `!=`, `<`, `>`, `<=`,
  `>=`) and `toString(LogicalOp)` gives `AND` / `OR`, for messages.

### Builders

Small functions that make trees readable in tests (and in the planner). Each
takes its children **by value** and moves them into the new node.

| Builder | Builds |
| --- | --- |
| `col("age")` | `ColumnRef { nullopt, "age" }` |
| `col("employees", "age")` | `ColumnRef { "employees", "age" }` |
| `lit(30)`, `lit(2.5)`, `lit("Sales")`, `lit(true)` | `Literal` holding that `Value` (Integer, Float, String, Boolean) |
| `cmp(op, a, b)` | `Comparison { op, a, b }` |
| `andExpr(a, b)`, `orExpr(a, b)` | `Logical { And / Or, a, b }` |
| `notExpr(a)` | `Not { a }` |

`age >= 30 AND age <= 40` is

```cpp
andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)),
        cmp(ComparisonOp::LTE, col("age"), lit(40)))
```

(`and`, `or` and `not` are reserved words in C++, hence the `Expr` suffix.)

**Copying a tree** (step 9). `Expr` can't be copied, because a node owns its
children. `clone(expr)` returns a **deep copy**: new nodes all the way down,
with the same operators, column names, qualifiers and literal values. A null
child stays null. The copy doesn't depend on the original, which may be
destroyed first.

```cpp
Expr clone(Expr const& expr);
```

### evaluate

```cpp
Result<Mask> evaluate(Expr const& expr, Table const& table);
```

On success the mask has exactly `table.rowCount()` flags, each 0 or 1. Row i
is set when the predicate is **TRUE** for row i: not when it is FALSE, and not
when it is unknown because of a NULL (see [NULL](#null)). Neither argument is
modified.

**Operands.** A `ColumnRef` gives that column's value in each row. A
`Literal` gives the same value for every row ("broadcast"). So all four
shapes work: column vs literal, literal vs column, column vs column (row by
row), literal vs literal (the same answer for every row).

**Comparisons** follow [the type rules](#which-comparisons-are-allowed)
exactly. The type check uses the operands' types (the column's type from the
schema, or the literal's type), not the row values. So it happens **once per
comparison, before any row is looked at**, and an empty table still reports a
type error.

**AND, OR, NOT** combine their children's results with SQL's three-valued
logic ([Three-valued logic](#three-valued-logic)). Inside the evaluator every row is
TRUE, FALSE or unknown; only the final mask collapses that to 1 (TRUE) or 0.
Both sides of AND/OR are always evaluated: there is no short-circuit on data,
so a query with a type error fails whatever the rows contain.

### Errors

Checked as the tree is walked; the first error found is returned, and no mask.

| Problem | Code | Example |
| --- | --- | --- |
| Operand types not allowed together | `TypeMismatch` | `age = '30'`, `active = 1`, `active < true` |
| Column not in the table | `NotFound` | `height > 180`, `AGE = 30` (names are case-sensitive) |
| `ColumnRef` qualified with another table's name | `NotFound` | `orders.age = 30` evaluated on `employees` |
| Operand where a predicate is expected | `InvalidArgument` | `WHERE active` as a bare column: plan it as `active = true` |
| Predicate where an operand is expected | `InvalidArgument` | `(age > 30) = true` |
| A child pointer is null | `InvalidArgument` | `Expr { Not { nullptr } }` (the builders never do this) |

`TypeMismatch` and `NotFound` are mistakes in the **query**. `InvalidArgument`
means the **tree** has the wrong shape, which is a bug in whoever built it.

Messages follow [Messages](#messages): they name the operator, the column and
the types, never a value. **A literal is a value**: `age = 'hunter2'` must not
put `hunter2` in the message, since a query can contain private data.

## Operators

A query runs as a tree of **operators** in the iterator ("Volcano") model,
the same model the server uses. The root asks its child for the next batch of
rows, that child asks its own child, and so on down to a scan of a table. Rows
travel up in **batches**, a few at a time, instead of one row or the whole
table at once.

```
execute(root)
  └─ ProjectionOperator  {id, age}        keeps and orders columns
       └─ FilterOperator  age >= 30 …     keeps the rows that pass
            └─ ScanOperator  employees, 4 reads the table in batches of 4
```

### Batch

```cpp
struct Batch {
    Table rows;                           // the rows of this batch
    std::vector<std::size_t> sourceRows;  // for each row, its index in the scanned table
};
```

- `rows` is a `Table`: the batch's columns with their `Schema`, its row count
  (`rows.rowCount()`), and the **source table's name**, so a qualified
  column (`employees.age`) still resolves when a filter evaluates a batch.
- `sourceRows[i]` is the row number, in the scanned table, of row i of the
  batch. **Invariant:** `sourceRows.size() == rows.rowCount()`.
- The plan describes "the offset of the first row". That is true for a scan's
  batches (`sourceRows` is `offset, offset + 1, …`), but not after a filter
  has dropped rows. One index per row stays true through every operator, so a
  mask filter works anywhere in the plan, not only right above the scan.
- A batch **owns** its rows (they are copied out of the table). Changing the
  table later doesn't change a batch already returned.

### The Operator interface

```cpp
class Operator {
public:
    virtual ~Operator() = default;
    virtual Status open() = 0;
    virtual Result<std::optional<Batch>> next() = 0;
    virtual void close() = 0;
    virtual Schema const& outputSchema() const = 0;
};
```

| Function | Contract |
| --- | --- |
| `open()` | Prepares to produce rows, opening children first. Errors are returned here when they can be known before reading (bad batch size, unknown projected column). Calling `open()` again after `close()` **starts over** from the first row |
| `next()` | The next batch; an empty `std::optional` when there are no more rows. After the end, every further call returns the end again. A batch returned is **never empty**: the end is signalled by the empty optional, not by a zero-row batch |
| `close()` | Releases what `open()` set up, closing children. Safe to call after a failed `open()`, and more than once |
| `outputSchema()` | The schema of the batches this operator returns. Valid from a successful `open()` on, **including after `close()`**, until the next `open()`. So `close()` must not clear it; `open()` rebuilds it |

Order of calls: `open()`, then `next()` until the end (or an error), then
`close()`. Calling `next()` before `open()` is a precondition violation.

- **Ownership.** A parent owns its child as `std::unique_ptr<Operator>`.
  Operators that own children can't be copied.
- **Virtual destructor.** Operators are destroyed through a pointer to
  `Operator`; without a virtual destructor only the base part would be
  destroyed.

### ScanOperator

`ScanOperator(Table const& table, std::size_t batchSize)` reads `table` in
batches of `batchSize` rows; the last batch holds what is left.

- 10 rows in batches of 4 give batches of 4, 4 and 2 rows, with `sourceRows`
  0–3, 4–7, 8–9.
- An empty table gives no batch at all: the first `next()` is the end.
- `batchSize` 0: `open()` returns `InvalidArgument`.
- Output schema and batch name: the table's.
- **Lifetime.** The scan keeps a reference to `table`, so the table must
  outlive the scan. Building a scan from a temporary table doesn't compile
  (`ScanOperator(Table&&, std::size_t)` is deleted).

### FilterOperator

Keeps the rows that pass, in their original order, with all their columns
and their `sourceRows`. Output schema: the child's.

| Mode | Constructor | Row i of a batch passes when |
| --- | --- | --- |
| 1, predicate | `FilterOperator(std::unique_ptr<Operator> child, Expr predicate)` | `evaluate(predicate, batch.rows)` sets row i |
| 2, external mask | `FilterOperator(std::unique_ptr<Operator> child, Mask mask)` | `mask[batch.sourceRows[i]]` is non-zero |

- Mode 2 is how decrypted masks from the server enter the engine. The mask
  covers the **whole scanned table**, so it is indexed by source row, not by
  position in the batch.
- **Empty batches are skipped.** When no row of a batch passes, the filter
  asks its child for the next batch instead of returning an empty one. If no
  row passes at all, the first `next()` is the end.
- Errors from `next()`: anything `evaluate` returns (`TypeMismatch`,
  `NotFound`, …); in mode 2, `InvalidArgument` when a source row is past the
  end of the mask.
- A null child: `open()` returns `InvalidArgument`.

### ProjectionOperator

`ProjectionOperator(std::unique_ptr<Operator> child, std::vector<std::string> columns)`
keeps the listed columns, in the listed order. `{"*"}` keeps every column, in
the child's order.

The names are resolved in `open()`, after the child is open, against the
child's `outputSchema()`. So every error below comes from `open()`, before
any row is read:

| Problem | Code |
| --- | --- |
| A name not in the child's schema (case-sensitive) | `NotFound`, naming it |
| The same name twice (`SELECT age, age`) | `AlreadyExists` (the output schema can't hold it) |
| An empty list | `InvalidArgument` |
| `*` together with other names | `InvalidArgument` |
| A null child | `InvalidArgument` |

Batches keep their `sourceRows` and the source table's name.

### HashJoinOperator

An **inner equi-join**: every pair of rows, one from each input, whose key
columns hold equal values. Rows without a partner are dropped (dave, who has
no orders, and order 106, whose user doesn't exist).

```cpp
struct JoinInput {
    std::unique_ptr<Operator> child;  // the rows of this side
    std::string table;                // qualifier for this side's columns
    std::string key;                  // key column, as named in child's output
};

HashJoinOperator(JoinInput build, JoinInput probe);
```

```
execute(root)
  └─ HashJoinOperator  users.id = orders.user_id
       ├─ build: ScanOperator  users    drained into a hash table in open()
       └─ probe: ScanOperator  orders   read one batch per next()
```

**Build and probe.** `open()` opens both children, checks the keys, then
reads the **whole** build input: its rows are copied into one table, and a
hash table maps each key value to the positions of the rows that have it.
`next()` reads **one** batch of the probe input and looks each row's key up.
The planner should put the smaller input on the build side; the join doesn't
choose.

**Output.**

| | |
| --- | --- |
| Schema | The build child's columns, then the probe child's, each renamed `table.column` with that side's qualifier: `users.id, users.name, users.active, orders.id, orders.user_id, orders.amount` |
| Row order | Probe rows in the order they arrive; for each, its matching build rows in the order they were built |
| Duplicates | A key on m build rows and n probe rows gives all m × n pairs |
| Batches | One per probe batch that has at least one match. It can hold **more** rows than the probe batch (a key with several build rows). Never empty, as for every operator |
| Batch name | `"join"` |
| `sourceRows` | `0, 1, 2, …` across the whole output. A joined row has no single row in a scanned table, so the join's output is a new relation, numbered from 0. `open()` after `close()` numbers from 0 again |

**Why qualifiers are passed in.** An `Operator` doesn't know which table its
rows came from (a `Schema` has no table name), and the build input may be
empty, so the join can't learn the name from a batch. The planner knows it
from the query. It also makes a self-join possible: `users AS u1 JOIN users
AS u2` uses the qualifiers `u1` and `u2`.

**After a join, a column's name is the qualified name.** A filter or
projection above a join refers to `orders.amount` as one name:
`col("orders.amount")`, `{"orders.id", "users.name"}`. `col("orders",
"amount")` doesn't resolve there (the batch is named `"join"`, see
[evaluate errors](#errors-1)); turning the query's `orders.amount` into the
right name is the planner's job.

**Keys.**

- Both key columns must have the **same type**. Integer and Float don't mix,
  though a comparison would allow it: a hash table finds equal *values of
  one type*, and `1` and `1.0` hash differently.
- **Float keys are rejected**, even on both sides. Equality on doubles is
  exact (`0.1 + 0.2 != 0.3`, see rule 6) and NaN equals nothing, so a Float
  join would silently miss rows.
- Integer, String and Boolean keys are allowed.
- **NULL keys never match** (step 8): a row whose key is NULL is not put in
  the hash table, and a probe row whose key is NULL is skipped. Each column of
  the output keeps its source column's `nullable` flag.

**Errors**, all from `open()`, before any row of either input is read:

| Problem | Code |
| --- | --- |
| A key column not in its child's schema (case-sensitive) | `NotFound`, naming it |
| Key types differ, or a key is Float | `TypeMismatch` |
| The two sides would give the same output name (the same qualifier on both sides of a self-join) | `AlreadyExists` |
| A null child, or an empty qualifier | `InvalidArgument` |
| A child's `open()` fails, or the build child's `next()` fails while draining | that error |

When `open()` fails, every child it opened is closed again before it returns.
An error from the probe child's `next()` is returned by the join's `next()`.

**Lifecycle**, as for every operator: `close()` closes both children and
frees the hash table and the build rows; `outputSchema()` stays valid after
`close()`; `open()` after `close()` starts over and reads the build input
again.

### execute

```cpp
Result<Table> execute(Operator& root);
```

Runs a plan to completion: `open()`, `next()` until the end, then `close()`.
The rows of every batch are appended, in order, to one table named `"result"`
with schema `root.outputSchema()`.

- No rows (an empty table, or nothing passed the filter) give an empty
  `"result"` table that still has the output schema.
- On an error from `open()` or `next()`, that error is returned, and no
  table.
- `close()` is called **exactly once, always**: also after a failed `open()`,
  because a parent may have opened its children before failing.
- The plan can be executed again afterwards, with the same result.

## Plans and the engine facade

*(Step 9.)* A `Plan` is everything the engine needs for one query, in engine
types only: no protobuf, no gRPC, no catalog. The [engine service](#the-engine-as-a-service)
fills it from an `EngineRequest`; tests build it in code. The facade
(`Engine.h`) is the library's one public entry point: give it a plan, get
rows back.

```
EngineRequest ──(step 10)──▶ Plan ──validate──▶ buildOperatorTree ──▶ operators ──▶ rows
```

### Plan

```cpp
// Plan.h
struct JoinSpec {                  // mirrors main's JoinClause (equi-join)
    std::string leftTable;
    std::string leftColumn;
    std::string rightTable;
    std::string rightColumn;
};

inline constexpr std::size_t kDefaultBatchSize = 1024;

struct Plan {
    std::map<std::string, Table> tables;      // by name; key == table.name()
    std::map<std::string, Mask> masks;        // decrypted filter results, per table
    std::map<std::string, Expr> predicates;   // plaintext filters, per table
    std::optional<JoinSpec> join;
    std::vector<std::string> projection;      // empty means *
    std::size_t batchSize = kDefaultBatchSize;
};

Status validate(Plan const& plan);
```

| Field | Meaning |
| --- | --- |
| `tables` | The tables the query reads, each stored under its own name. One table without a join, exactly the join's two with one |
| `masks` | For a table, a `Mask` with one flag per row of that table: the **host's decrypted filter result**. Non-zero keeps the row (as `FilterOperator`'s mask mode) |
| `predicates` | For a table, an `Expr` evaluated on that table's rows. For **plaintext reference tests**: it lets a test compare the encrypted path's mask with the same filter done in plaintext |
| `join` | An inner equi-join `leftTable.leftColumn = rightTable.rightColumn`, or none |
| `projection` | The output columns, in order. Empty or `{"*"}`: every column. With a join, names are **qualified** (`users.name`) |
| `batchSize` | Rows per scan batch. Changes how rows are grouped into batches, never which rows come out |

A `Plan` is move-only (it holds `Expr`s). The engine never changes a plan:
every function takes `Plan const&`, so one plan can be run any number of
times.

### validate

`validate(plan)` checks the whole plan **before anything is built**, and
returns the first problem it finds, in this order:

| # | Rule | Code |
| --- | --- | --- |
| 1 | `batchSize` is at least 1 | `InvalidArgument` |
| 2 | There is at least one table | `InvalidArgument` |
| 3 | Every table is stored under its own name (`tables["staff"]` holding a table named `employees` is a mistake) | `InvalidArgument`, naming the key |
| 4 | **With a join:** both join tables are in `tables` | `NotFound`, naming the table |
| 5 | The join's two tables differ (a self-join needs aliases, which a plan doesn't have yet) | `InvalidArgument` |
| 6 | No other table is in `tables` | `InvalidArgument`, naming the extra table |
| 7 | Both key columns exist in their tables | `NotFound`, naming the column |
| 8 | The key columns have the same type, and it is not Float (same rules as [HashJoinOperator](#hashjoinoperator)) | `TypeMismatch` |
| 9 | **Without a join:** exactly one table | `InvalidArgument` |
| 10 | Every mask belongs to a table in the plan | `NotFound`, naming the table |
| 11 | A mask has exactly `rowCount()` flags (not fewer, and not more either) | `InvalidArgument` |
| 12 | Every predicate belongs to a table in the plan | `NotFound`, naming the table |
| 13 | No table has both a mask and a predicate | `InvalidArgument`, naming the table |
| 14 | A predicate is valid for its table: whatever `evaluate` would return on it (unknown column, type error, bare column, …), found **without reading a row** | `evaluate`'s code |
| 15 | Projection: `*` is alone | `InvalidArgument` |
| 16 | Projection with a join: every name is qualified | `InvalidArgument`, naming it |
| 17 | Every projected name resolves: a qualified name's table is in the plan and has the column; a plain name (no join) is a column of the one table | `NotFound`, naming it |
| 18 | No column is projected twice. Without a join, `age` and `employees.age` are the **same** column | `AlreadyExists` |

- Masks, predicates and projected names are checked one at a time: rules
  10–11 for each mask, 12–14 for each predicate, 15–18 for each projected
  name from left to right. So `{"email", "*"}` reports `email` (rule 17)
  first. Tests only ever break one rule per plan.
- A predicate refers to **its own table's** columns only: a filter on `users`
  can't use `orders.amount`. Use plain names (`age`) or names qualified with
  that table (`employees.age`).
- Without a join, the projection may use plain or qualified names; the
  output column has the table's own name (`employees.age` → `age`).
- A qualified name splits at its **first** dot. The rest is the column name
  exactly as written, so `age.` and `users.name.` are not found (rule 17).
- Messages follow [Messages](#messages): names, never values.

### buildOperatorTree

```cpp
// PlanBuilder.h
Result<std::unique_ptr<Operator>> buildOperatorTree(Plan const& plan, ExecutionContext const& context = { });
Result<std::unique_ptr<Operator>> buildOperatorTree(Plan&&, ExecutionContext const& context = { }) = delete;
```

Validates the plan (returning `validate`'s error, and no tree), then builds
it from the step 6 and 7 operators, unchanged:

```
ProjectionOperator  projection (or *)
  └─ HashJoinOperator  build: left, probe: right        (only with a join)
       ├─ FilterOperator  mask or predicate of left     (only if given)
       │    └─ ScanOperator  left table, batchSize
       └─ FilterOperator  mask or predicate of right    (only if given)
            └─ ScanOperator  right table, batchSize
```

- **Left is the build side**, right is the probe side, so the output columns
  are the left table's, then the right table's, as in SQL's `SELECT *`.
- A mask goes to `FilterOperator`'s mask mode (copied); a predicate to its
  predicate mode, as a `clone`, so the plan keeps its own.
- The root is always a `ProjectionOperator`.
- **Lifetime.** The scans refer to the plan's tables, so the tree must not
  outlive the plan. Building from a temporary plan doesn't compile.

### execute and executeStreaming

```cpp
// Engine.h
using BatchSink = std::function<Status(Table const& batch)>;

Result<Table> execute(Plan const& plan, ExecutionContext const& context = { });
Status executeStreaming(Plan const& plan, BatchSink sink, ExecutionContext const& context = { });
```

`context` carries the deadline and the memory budget, see
[Execution context](#execution-context). The default has neither.

**`execute(plan)`** builds the tree and runs it with
[`execute(Operator&)`](#execute): one table named `"result"`, every row, the
output schema even when no row passes.

**`executeStreaming(plan, sink)`** builds the tree, then calls `sink` once
per output batch, in order, with that batch's rows (a `Table` with the
output schema). For a host that sends rows on as they come, instead of
holding the whole result.

| Situation | Result |
| --- | --- |
| Every batch delivered | `Ok` |
| No row passes | `Ok`, and the sink is **never called** |
| Invalid plan | `validate`'s error; the sink is never called |
| `open()` or `next()` fails | That error; no further calls to the sink |
| The sink returns an error (say the client went away) | That error, unchanged; no further `next()` or sink call |
| Empty `sink` (`BatchSink {}`) | `InvalidArgument`, before anything else |

In every case the tree is **closed exactly once** before returning, as in
`execute(Operator&)`.

Both functions give **the same rows in the same order**: concatenating the
streamed batches gives `execute(plan)`'s table.

## The engine as a service

*(Step 10.)* The engine runs as its own process behind the project's
transport layer. A client sends one `EngineRequest` and receives a stream of
`EngineResultBatch`es.

```
client code                                                    service process
───────────                                                    ───────────────
EngineRequest ─▶ EngineClientTransport ══ gRPC ══▶ EngineServerTransport ─▶ handler
                                                                              │ toPlan
                                                                              ▼
callback ◀─ EngineResultBatch ◀═══════ stream ═══════ writer ◀─ toBatch ◀─ executeStreaming
```

Three layers, and what each one may know:

| Layer | Target | Knows protobuf/gRPC | Knows the engine core |
| --- | --- | --- | --- |
| Engine core | `hegadb_plaintext_query_engine` | no | — |
| Transport | `hegadb_engine_transport_types` (INTERFACE), `hegadb_engine_server_transport`, `hegadb_engine_client_transport` | only in `src/grpc/` and `include/.../grpc/` | no |
| Service | `hegadb_plaintext_query_engine_service` (library), `plaintext_query_engine_microservice` (executable) | no | yes |

The core links nothing from transport. No public header outside
`transport/grpc/` includes a protobuf or gRPC header.

### Transport types

`hegadb/transport/types/EngineTypes.h`, namespace `hegadb::transport`. Plain
structs, standard library only.

```cpp
enum class EngineDataType { Unspecified, Integer, Float, String, Boolean };

struct EngineColumn {
    std::string name;
    EngineDataType type { EngineDataType::Unspecified };
    bool nullable { true };
};

struct EngineValue {
    bool valid { false };          // false: NULL, and data is ignored
    std::variant<std::monostate, std::int64_t, double, std::string, bool> data;
};

using EngineRow = std::vector<EngineValue>;

struct EngineTable {
    std::string name;
    std::vector<EngineColumn> columns;
    std::vector<EngineRow> rows;
};

struct EngineMask {
    std::string table;
    std::vector<std::uint8_t> flags;   // one per row, non-zero keeps the row
};

struct EngineJoin {
    std::string leftTable;
    std::string leftColumn;
    std::string rightTable;
    std::string rightColumn;
};

struct EngineRequest {
    std::string requestId;
    std::vector<EngineTable> tables;
    std::vector<EngineMask> masks;
    std::optional<EngineJoin> join;
    std::vector<std::string> projection;   // empty means *
    std::optional<std::chrono::milliseconds> timeout;   // see The client's timeout
};

enum class EngineStatusCode {
    Ok, InvalidArgument, NotFound, AlreadyExists, TypeMismatch,
    ResourceExhausted, DeadlineExceeded, Internal,
    Cancelled                              // client side only
};

struct EngineStatus {
    EngineStatusCode code { EngineStatusCode::Ok };
    std::string message;
    bool ok() const noexcept { return code == EngineStatusCode::Ok; }
};

struct EngineResultBatch {
    std::string requestId;
    std::vector<EngineColumn> columns;
    std::vector<EngineRow> rows;
    bool lastBatch { false };
    EngineStatus status;
};
```

String **values** are bytes, as in [Types](#cell-values): text that isn't valid
UTF-8 arrives unchanged. Names (tables, columns) are UTF-8.

A request carries no predicates: those are for plaintext reference tests
(see [Plan](#plan)). Rows per batch is the service's setting, not the client's.

### The stream

A **complete** stream is zero or more data batches, then exactly one closing
batch:

| Message | `columns` | `rows` | `lastBatch` | `status` |
| --- | --- | --- | --- | --- |
| Data batch | output columns | at least one | `false` | `Ok` |
| Closing batch, success | output columns, **also when no row matched** | none | `true` | `Ok` |
| Closing batch, failure | none | none | `true` | the error |

Every message carries the request's `requestId`. Batches arrive in order.
After a failure, data batches that already arrived are not a result.

### Statuses on the wire

There are two kinds of failure, and they travel differently:

| What failed | Example | gRPC status | The client sees |
| --- | --- | --- | --- |
| **The query** | unknown column, wrong mask length | `OK` | `executeStream` returns the closing batch's `EngineStatus` |
| **The call** | server unreachable, handler threw | not `OK` | `executeStream` throws `std::runtime_error` |
| **The client's timeout** | the answer took longer than `EngineRequest::timeout` | `DEADLINE_EXCEEDED`, or `OK` if the server noticed first | `executeStream` returns `DeadlineExceeded` |

So `TypeMismatch`, which gRPC has no code for, arrives as itself. Each engine
`StatusCode` maps to the `EngineStatusCode` of the same name.

### Transport interfaces

Namespace `hegadb::transport`, headers in `hegadb/transport/`.

```cpp
// EngineServerTransport.h
using EngineBatchWriter = std::function<bool(EngineResultBatch const&)>;

class EngineServerTransport {
public:
    using RequestHandler = std::function<void(EngineRequest const&, EngineBatchWriter)>;
    using MetricsProvider = std::function<std::string()>;            // step 13

    virtual ~EngineServerTransport() = default;
    virtual void setRequestHandler(RequestHandler handler) = 0;
    virtual void setMetricsProvider(MetricsProvider provider) = 0;   // step 13
    virtual void start() = 0;
    virtual void wait() = 0;
    virtual void shutdown() = 0;
    virtual std::string address() const = 0;
};

// EngineClientTransport.h
class EngineClientTransport {
public:
    using BatchCallback = std::function<bool(EngineResultBatch const&)>;

    virtual ~EngineClientTransport() = default;
    virtual EngineStatus executeStream(EngineRequest const& request, BatchCallback callback) = 0;
    virtual std::string metrics() = 0;                               // step 13
};

// EngineServerTransportFactory.h / EngineClientTransportFactory.h
static std::unique_ptr<EngineServerTransport> createGrpc(std::string const& addr);
static std::unique_ptr<EngineClientTransport> createGrpc(std::string const& addr);
```

**Server**

- `setRequestHandler` is called before `start`. The handler runs on several
  threads at once, one per running call, so it must be thread-safe.
- `start()` returns once the server is listening. It throws
  `std::runtime_error` if it can't listen, including when another server
  already has the port.
- `address()` is the address given; after `start()`, port `0` is replaced by
  the port really in use.
- `wait()` blocks until `shutdown()` is called, from any other thread.
- `shutdown()` may be called twice, or before `start()`. The destructor
  shuts down too.
- The writer returns `false` when the client has gone. The handler should
  then stop.
- Without a handler, the call fails with `FAILED_PRECONDITION`.
- If the handler throws, the call fails with `INTERNAL` and the fixed text
  `internal error`. The exception's own text is not sent: it may contain
  cell values. The server keeps running.

**Client**

- The callback receives every message in order, including the closing batch.
- The return value is the closing batch's status.
- A callback that returns `false` cancels the call: it isn't called again,
  and `executeStream` returns `Cancelled`. It doesn't throw.
- A stream that ends without a closing batch was cut short: it throws, even
  if gRPC says `OK`.
- Creating a client doesn't connect. The first call does.

Messages of up to 64 MiB are accepted in both directions, as in the query
transport. The connection is **not encrypted**.

### Mapping requests to plans

Namespace `hegadb::plaintext::service`, headers in
`hegadb/plaintext_query_engine/service/`.

```cpp
// RequestMapper.h
Result<Plan> toPlan(transport::EngineRequest const& request, Limits const& limits);
transport::EngineResultBatch toBatch(Table const& table, std::string const& requestId);
transport::EngineStatus toEngineStatus(Status const& status);

// EngineService.h
transport::EngineServerTransport::RequestHandler makeRequestHandler(Limits const& limits);
transport::EngineServerTransport::RequestHandler makeRequestHandler(
    Limits const& limits, std::shared_ptr<EngineResources> resources);   // see Limits and timeouts
```

`toPlan` checks only what a `Plan` can't express, and leaves the rest to
[`validate`](#validate):

| Problem | Code |
| --- | --- |
| More than `maxInputRows` rows over all tables (checked first) | `ResourceExhausted` |
| `inputBytes(request)` over `maxInputBytes` (checked second, still before any row is copied) | `ResourceExhausted` |
| Two tables, or two masks, for the same table name | `AlreadyExists`, naming it |
| A column of type `Unspecified` | `InvalidArgument`, naming it |
| A value with `valid` true and no data | `InvalidArgument` |
| Anything `Schema::addColumn` or `Table::appendRow` rejects | their code |

`plan.batchSize` is `limits.batchSize`. A value with `valid` false becomes
NULL, whatever its data.

`toBatch` gives a data batch: the table's columns (name, type, nullable) and
all its rows, `lastBatch` false, status `Ok`. NULL becomes `valid` false with
no data.

The handler answers every request with a complete stream, including a
rejected one. It stops as soon as the writer returns `false`.

### Configuration

```cpp
// Config.h
// Limits is in the engine core: see Limits and timeouts. service::Limits
// is the same type.

struct Config {
    std::string listenAddress { "127.0.0.1:50053" };
    std::string logLevel { "info" };
    Limits limits;
};

using Environment = std::function<std::optional<std::string>(std::string const& name)>;

Result<Config> loadConfig(std::vector<std::string> const& args, Environment const& env);
```

| Setting | Flag | Environment variable | Default |
| --- | --- | --- | --- |
| Listen address | `--listen` | `HEGADB_ENGINE_LISTEN` | `127.0.0.1:50053` |
| Log level | `--log-level` | `HEGADB_ENGINE_LOG_LEVEL` | `info` |
| Rows per batch | `--batch-size` | `HEGADB_ENGINE_BATCH_SIZE` | `1024` |
| Input rows per request | `--max-input-rows` | `HEGADB_ENGINE_MAX_INPUT_ROWS` | `1000000` |
| Input bytes per request | `--max-input-bytes` | `HEGADB_ENGINE_MAX_INPUT_BYTES` | `268435456` (256 MiB) |
| Result rows per request | `--max-result-rows` | `HEGADB_ENGINE_MAX_RESULT_ROWS` | `1000000` |
| Result bytes per request | `--max-result-bytes` | `HEGADB_ENGINE_MAX_RESULT_BYTES` | `268435456` (256 MiB) |
| Queries at the same time | `--max-concurrent-queries` | `HEGADB_ENGINE_MAX_CONCURRENT_QUERIES` | `8` |
| Memory over all queries | `--memory-budget-bytes` | `HEGADB_ENGINE_MEMORY_BUDGET_BYTES` | `1073741824` (1 GiB) |
| Time per query | `--query-timeout-ms` | `HEGADB_ENGINE_QUERY_TIMEOUT_MS` | `30000` |

- A flag beats the environment, which beats the default. A flag's value is
  the next argument (`--listen 127.0.0.1:6000`).
- `args` doesn't include the program name.
- The executable also takes `--help`: it prints the settings and exits.
- `InvalidArgument`, naming the flag or variable: an unknown flag, a flag
  without a value, an empty address, a level that isn't `trace`, `debug`,
  `info`, `warn`, `error`, `critical` or `off`, or a number that isn't a whole
  decimal number of at least 1. The timeout may be at most `86400000` (a day).
- The default address accepts connections from **this machine only**: requests
  hold decrypted rows, and the connection isn't encrypted.
- What the service logs: see [Logging](#logging).

### Logging

*(Step 11.)* Requests hold decrypted patient data. The logs must stay useful
without ever containing any of it, so what may be logged is a closed list:

| Allowed | Never |
| --- | --- |
| request ID (in its [loggable form](#request-context)), counts of tables, rows and batches, duration, status **code** | cell values, masks, table and column names, projections, status **messages**, exception texts |

Names and messages are on the "never" side because the client writes them: a
value pasted into a column name would come back in `column '…' not found`. The
client still receives the full message. The log has the code, and the request
ID to connect the two.

#### Request context

```cpp
// include/hegadb/plaintext_query_engine/RequestContext.h, engine core
struct RequestContext {
    std::string requestId;                          // loggable form
    std::chrono::steady_clock::time_point start;
    std::size_t tableCount { 0 };
};

std::string loggableRequestId(std::string const& requestId);
RequestContext makeRequestContext(std::string const& requestId, std::size_t tableCount);
```

- `loggableRequestId` returns the ID unchanged if it is 1 to 64 characters, all
  ASCII letters, digits, `-`, `_` or `.`. Anything else becomes `<invalid>`.
  A line break in an ID could otherwise forge a log line.
- `makeRequestContext` stores the loggable form and starts the clock. Batches
  still carry the client's own ID, unchanged.
- The header uses the standard library only: the core has no logger.
- An ID is logged as it is, so a client must not put data in it.

#### Status names

```cpp
// Status.h
std::string_view toString(StatusCode code) noexcept;   // "Ok", "NotFound", …
```

The enumerator's own name. A value outside the enum gives `Unknown`.

#### Scoped timer

```cpp
// service/ScopedTimer.h, namespace hegadb::plaintext::service
class ScopedTimer {
public:
    explicit ScopedTimer(RequestContext const& context);
    ~ScopedTimer();
    ScopedTimer(ScopedTimer const&) = delete;
    ScopedTimer& operator=(ScopedTimer const&) = delete;
};
```

Its destructor logs the time since `context.start`, on every way out of the
scope, an exception included. It keeps copies of what it needs, so it may
outlive the context. It never throws.

#### Log events

```cpp
// service/LogEvents.h, namespace hegadb::plaintext::service
struct ResultCounts {
    std::size_t rows { 0 };
    std::size_t batches { 0 };      // data batches, not the closing one
};

void logReceived(RequestContext const& context, std::size_t rowsIn);
void logPlanned(RequestContext const& context);
void logFinished(RequestContext const& context, ResultCounts const& sent);
void logFailed(RequestContext const& context, StatusCode code, ResultCounts const& sent);
void logCancelled(RequestContext const& context, ResultCounts const& sent);
```

No parameter can hold a value, a name or a message. That is the redaction rule,
enforced by the types.

| Event | Level | Text |
| --- | --- | --- |
| Received | `info` | `request=<id> event=received tables=<n> rows_in=<n>` |
| Planned: mapped, and accepted by `validate` | `debug` | `request=<id> event=planned` |
| Finished | `info` | `request=<id> event=finished status=Ok rows_out=<n> batches=<n>` |
| Failed | `warn` | `request=<id> event=failed status=<code> rows_out=<n> batches=<n>` |
| Cancelled: the client went away | `info` | `request=<id> event=cancelled rows_out=<n> batches=<n>` |
| Timer | `info` | `request=<id> event=timer duration_ms=<n.nnn>` |

Every request logs, in this order: `received`; `planned`, if it got that far;
exactly one of `finished`, `failed` or `cancelled`; and last, exactly one
`timer`. If the handler throws, it logs `failed status=Internal` and lets the
exception continue to the transport.

A client that is gone when a successful result's closing batch is written
counts as `cancelled`. A failed request stays `failed`, whether or not the
client hears about it.

Only `main.cpp`, `LogEvents.cpp` and `ScopedTimer.cpp` may write to a log or to
the console. The engine core and the engine transport never do.

### Limits and timeouts

*(Step 12.)* The engine refuses work it can't afford instead of crashing.
Over a limit means an error; nothing waits in a queue and nothing spills to
disk.

```cpp
// include/hegadb/plaintext_query_engine/Limits.h, engine core
struct Limits {
    std::size_t batchSize { kDefaultBatchSize };
    std::size_t maxInputRows { 1'000'000 };
    std::size_t maxInputBytes { 256 MiB };
    std::size_t maxResultRows { 1'000'000 };
    std::size_t maxResultBytes { 256 MiB };
    std::size_t maxConcurrentQueries { 8 };
    std::size_t memoryBudgetBytes { 1 GiB };
    std::chrono::milliseconds queryTimeout { 30'000 };
};
```

| Over | Code | When |
| --- | --- | --- |
| `maxConcurrentQueries` | `ResourceExhausted` | at the start of the request, before anything else is done |
| `maxInputRows`, `maxInputBytes` | `ResourceExhausted` | before any row is copied |
| `maxResultRows`, `maxResultBytes` | `ResourceExhausted` | before the batch that would go over is sent |
| `memoryBudgetBytes`, all queries together | `ResourceExhausted` | before the memory is used |
| `queryTimeout`, or the client's timeout if that is sooner | `DeadlineExceeded` | at the next check |

Exactly at a limit is allowed. A refused request gets a complete stream (a
closing batch with the error), and other queries aren't affected.

#### Size estimate

```cpp
// MemoryBudget.h
std::size_t estimatedBytes(Value const& value);   // sizeof(Value), plus the length of a text
std::size_t estimatedBytes(Row const& row);       // its values
std::size_t estimatedBytes(Table const& table);   // its cells; an empty table is 0

// service/RequestMapper.h: the same rule before the rows are copied, plus one
// byte per mask flag
std::size_t inputBytes(transport::EngineRequest const& request);
```

An estimate, not a measurement: spare capacity in vectors, column names and
the join's hash index aren't in it.

#### Memory budget

```cpp
// include/hegadb/plaintext_query_engine/MemoryBudget.h, engine core
class MemoryBudget {                      // neither copyable nor movable
public:
    explicit MemoryBudget(std::size_t capacity) noexcept;
    std::size_t capacity() const noexcept;
    std::size_t bytesInUse() const noexcept;
};

class MemoryReservation {                 // movable, not copyable
public:
    MemoryReservation() = default;
    explicit MemoryReservation(MemoryBudget* budget) noexcept;
    ~MemoryReservation();
    Status grow(std::size_t bytes);
    void release() noexcept;
    std::size_t bytes() const noexcept;
};
```

- One budget is shared by all queries. `bytesInUse()` is never above
  `capacity()`, however many threads reserve at once.
- `grow` takes all the bytes or none: `ResourceExhausted` changes nothing.
- The destructor gives the bytes back. So does `release()`, after which the
  reservation can grow again.
- A moved-from reservation holds 0 bytes. Assigning to a reservation first
  gives back what it held.
- Without a budget (`nullptr`, or the default constructor) `grow` always
  succeeds and `bytes()` stays 0.
- The budget must outlive its reservations.

What a query reserves:

| Memory | From | To |
| --- | --- | --- |
| Its input, `inputBytes(request)` | before mapping | the end of the request |
| The join's copy of the build side | while reading it | `close()` |
| The join's current output batch, row by row | before each row is added | the next `next()`, or `close()` |
| The batch being sent | before it is converted | after the write |

Batches of at most `batchSize` rows inside scans, filters and projections
aren't counted. Neither are gRPC's own buffers: the request message was already
received, and each is at most 64 MiB.

#### Deadline

```cpp
// include/hegadb/plaintext_query_engine/Deadline.h, engine core
class Deadline {
public:
    using Clock = std::chrono::steady_clock;

    Deadline() = default;                                       // never expires
    explicit Deadline(Clock::time_point at) noexcept;
    static Deadline after(Clock::time_point start, std::chrono::milliseconds timeout) noexcept;
    static Deadline sooner(Deadline const& a, Deadline const& b) noexcept;

    bool expired() const noexcept;                              // now >= at
    Status check() const;                                       // Ok, or DeadlineExceeded
};
```

A timeout too large for the clock never expires. One of 0 or less has expired
already.

#### Execution context

```cpp
// include/hegadb/plaintext_query_engine/ExecutionContext.h, engine core
struct ExecutionContext {
    Deadline deadline;
    MemoryBudget* budget { nullptr };     // not owned; nullptr: memory isn't counted
};
```

`buildOperatorTree`, `execute(Plan)`, `executeStreaming` and the constructors
of all four operators take one as their last parameter, by default an empty one.

- **Every operator's `next()` checks the deadline first**, before it asks its
  child. That includes a call that would only return the end. Calling `next()`
  before `open()` is still `InvalidArgument`.
- `HashJoinOperator` can produce a huge batch from a small one, so it also
  checks at least once every 1024 output rows, and reserves each row before
  adding it.
- After such an error the tree is closed as after any other, and every
  reservation is given back.

Stopping is cooperative: the engine stops at the next check, not at once.

#### Concurrency gate

```cpp
// include/hegadb/plaintext_query_engine/ConcurrencyGate.h, engine core
class ConcurrencyGate {                   // neither copyable nor movable
public:
    class Pass;                           // movable, not copyable
    explicit ConcurrencyGate(std::size_t maxQueries);
    Result<Pass> enter();
    std::size_t active() const;
};
```

`enter()` never waits: over the cap it returns `ResourceExhausted`. The
destructor of the `Pass` leaves the gate. A moved-from pass leaves nothing.
The gate must outlive its passes.

#### Shared resources

```cpp
// service/EngineService.h
struct EngineResources {
    explicit EngineResources(Limits const& limits);
    MemoryBudget memory;
    ConcurrencyGate gate;
    Metrics metrics;            // step 13
};
```

All requests of one handler share one `EngineResources`. Pass your own to
watch it from outside (monitoring reads `memory.bytesInUse()`); otherwise the
handler creates one. After a request has ended, in any way, it holds nothing.

A refused request logs `received`, then `failed` with its code, as any other
failure.

#### The client's timeout

`EngineRequest::timeout` is how long the client is prepared to wait, from the
call to `executeStream` on. Empty means no limit of its own.

- It travels as gRPC's own call deadline, not in the message. The server's
  handler sees the time that is **left**, at least 0.
- The query's deadline is the sooner of the client's and `queryTimeout`, both
  counted from the moment the handler starts.
- When the client's time is up, `executeStream` returns `DeadlineExceeded`
  and doesn't throw. The callback may then not have seen a closing batch.

### Monitoring

*(Step 13.)* Operators see the service in two ways: numbers (`GetMetrics`) and
"are you there?" (the health check). Both answer even when every place in the
concurrency gate is taken, and neither counts as a query.

#### Metrics

```cpp
// include/hegadb/plaintext_query_engine/Metrics.h, engine core
class Metrics {                           // neither copyable nor movable
public:
    void recordQuery(std::size_t rowsIn) noexcept;
    void recordBatch(std::size_t rowsOut) noexcept;
    void recordError(StatusCode code) noexcept;
    void recordLatency(std::chrono::nanoseconds duration) noexcept;
    std::string render(std::size_t memoryBytesInUse) const;
};
```

Safe to use from several threads. Everything starts at 0 and counts since the
service started. `render` returns the
[Prometheus text format](https://prometheus.io/docs/instrumenting/exposition_formats/):
for each metric a `# HELP` line, a `# TYPE` line, then its samples. Every series
is always there, also at 0.

| Metric | Type | Counts |
| --- | --- | --- |
| `hegadb_engine_queries_total` | counter | requests received, refused ones too |
| `hegadb_engine_errors_total{code="NotFound"}` | counter | failed requests, one series per `StatusCode` except `Ok` |
| `hegadb_engine_rows_in_total` | counter | table rows in the requests received |
| `hegadb_engine_rows_out_total` | counter | result rows sent |
| `hegadb_engine_batches_sent_total` | counter | data batches sent, not closing batches |
| `hegadb_engine_memory_bytes_in_use` | gauge | `MemoryBudget::bytesInUse()` at this moment |
| `hegadb_engine_query_duration_seconds` | histogram | from `RequestContext::start` to the end of the request |

- `recordError` ignores `Ok` and values outside the enum.
- A request counts as at most one error. If the handler throws, that is
  `Internal`. A client that went away is not an error, as in the log.
- Every request is in the histogram exactly once, however it ended.
- Bucket bounds, in seconds: `0.001`, `0.002`, `0.005`, `0.01`, `0.02`, `0.05`,
  `0.1`, `0.2`, `0.5`, `1`, `2`, `5`, `+Inf`. Buckets are cumulative, and a
  duration exactly on a bound belongs to it. `_count` always equals the `+Inf`
  bucket, also while other threads are recording.
- **Redaction:** no parameter can hold a name, an ID, a value or a message.

`EngineResources` has a third member, `Metrics metrics`. The handler updates it.

#### GetMetrics

```proto
// engine_service.proto
rpc GetMetrics(GetMetricsRequest) returns (GetMetricsResponse);

message GetMetricsRequest {}
message GetMetricsResponse { string text = 1; }
```

```cpp
// EngineServerTransport
using MetricsProvider = std::function<std::string()>;
virtual void setMetricsProvider(MetricsProvider provider) = 0;

// EngineClientTransport
virtual std::string metrics() = 0;
```

- `setMetricsProvider` is called before `start`. The provider runs on several
  threads at once.
- Without a provider the call fails with `FAILED_PRECONDITION`. If the provider
  throws, it fails with `INTERNAL` and the fixed text `internal error`.
- `metrics()` throws `std::runtime_error` if the call fails.

#### Health

gRPC's standard service, `grpc.health.v1.Health`. After `start()` it reports
`SERVING` for the server as a whole (the empty name) and for
`hegadb.transport.grpc.PlaintextQueryEngine`. Any other name is `NOT_FOUND`.

`main.cpp` loads the configuration before it starts the server. With a wrong
configuration the process exits without ever listening, so a health check
can't succeed.

#### Sanitizer builds

`PQE_SANITIZE` is a CMake setting: empty (the default), `address` (with
undefined behaviour) or `thread`. Any other value stops the configuration. It
covers the engine, its service, its transport libraries and its tests. Use a
separate build directory for each.
