# Plaintext query engine — interface

The written contract of the engine. Code must match this document; when they
disagree, one of them is a bug. Later steps add sections (columns, tables,
expressions, joins).

## Types

### Cell values

Every cell holds exactly one `Value`
(`include/hegadb/plaintext_query_engine/Value.h`):

```cpp
using Value = std::variant<std::int64_t, std::string, bool, double>;
```

`typeOf(value)` reports its type as the engine's own `hegadb::plaintext::DataType`
(`DataType.h`). That enum is independent of the project's `hegadb::types::DataType`:
the engine depends on no other HEGA-DB module.

| C++ alternative | `DataType` | Range / meaning |
| --- | --- | --- |
| `std::int64_t` | `Integer` | −2^63 … 2^63 − 1, exact |
| `std::string` | `String` | bytes, compared case-sensitively |
| `bool` | `Boolean` | `true` / `false` |
| `double` | `Float` | IEEE 754 double, incl. `inf`, `-inf`, `NaN` |

`isNumeric(value)` is true for `Integer` and `Float` only. A `String` that looks
like a number (`'42'`) is **not** numeric: the engine never parses strings.

### Comparison operators

The six operators match the project's `hegadb::operations::ComparisonOp`:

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
(step 5) rejects the comparison. It never converts one side to make it fit.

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
