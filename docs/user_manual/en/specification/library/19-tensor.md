# 19. The tensor Package

The `tensor` package provides numeric kernels over arrays of the
four scalar element kinds `int`, `long`, `float` and `double`.
Tensor values are ordinary arrays (§4.10): the package introduces
no new type, elements are read and written with the subscripts
of §5, and the array members of §4.10 apply unchanged. §19.1
fixes the package form; §19.2 defines construction and shape
operations; §19.3 defines the elementwise kernels and
reductions; §19.4 defines the matrix product; §19.5 defines the
example layer; §19.6 fixes the error model; §19.7 fixes the
device backends.

## 19.1 Package Form

`tensor` is a standard library package (§3.9.4) with four
modules: the package root declares the same-name creation and
activation wrappers (`tensor.full(shape, 2.5)`), the
`tensor.kernel` module declares the rank-generic operation
kernels and the elementwise comparison surface, the
`tensor.index` module declares the selection and mutation family
(positional `gather1d`, `where`, `sort`/`argsort`,
`takeAlongAxis`, `unique`, the `scatter` family and the
`assignInto` write half), and the `tensor.device` module declares
stream orchestration and the residency census/transfer calls.
`import tensor;` brings the root wrappers into scope, and one
`import` of a submodule brings that module's names in; every
function is called by the fully qualified name of the module
that declares it (`tensor.kernel.add(a, b)`,
`tensor.index.where(mask, x, y)`, `tensor.device.deviceCount()`).
The package name
is single-segment (§3.3). Its declarations are the standard
library's `.n` source; the kernels are `native` functions
(§7.5) implemented by the native library shipped with the
toolchain, declared in `tensor.kernel`. Every kernel is a
blocking native function: it
declares a blocking section (§10.1), so the calling context
parks and the carrier lock is released while the kernel runs.
Argument admission is the package rule of §14.1.

Every family uses same-name overloads: the compiler selects the
declaration by argument type, so the element kind comes from
the typed arguments — the fill value for `full`, the
progression triple for `arange`, the array operands everywhere
else. An exact argument match selects over a wider one:
`arange(0, 10, -3)` selects the `int` overload, and `long`
arguments select the `long` one. The suffixed per-kind
declarations (`fullI`, `arangeD`, and their family) are
internal implementation of the overloads, not part of the
documented surface.

## 19.2 Construction and Shapes

- `full(n, value)` returns a rank-1 array of `n` copies of
  `value`; `full(dims, value)` fills the shape described by the
  rank-1 `int[]` `dims` instead. The element type is the type of
  `value`; every family member is selected by that type.
- `arange(n)` is the index spelling of the progression: `0`
  through `n - 1` in steps of one, `int` elements — the form
  that feeds `gather` and the subscript surfaces.
- `arange(start, stop, step)` returns the half-open arithmetic
  progression `start`, `start + step`, ... strictly before
  `stop`; the element type is the common type of the three
  arguments. `arange(0.0, 1.0, 0.25)` yields
  `0.0, 0.25, 0.5, 0.75`.
- A zero-filled array needs no kernel: sized creation `T[n]`
  is zero-initialized (§4.10); an all-ones array is
  `full(n, 1)`.
- `uniform(dims, low, high)` creates the dims-shaped array (the
  `full` creation rules: `dims` is a rank-1 `int[]`, the element
  count rides the §4.10 creation bound) and fills it row-major
  with `low + (high - low) * u`, one `u` per element drawn from
  the host pseudorandom number generator (PRNG) — the same
  seeded stream `math.random` reads, so
  a seeded run is reproducible through either surface. The
  element kind follows the bounds (`float`/`double`); the range
  is half-open, `[low, high)`.
- `reshape(a, shape)` returns the elements of `a` in the shape
  described by the rank-1 `int[]` `shape`, read and filled in
  row-major order; the product of the dimensions must equal the
  element count of `a`, and the result rank follows the global
  bound of §4.10 (a bracket-annotated result gets its rank
  checked against the annotation). One dimension of `shape` may
  be `-1`: it is inferred by dividing the element count by the
  product of the remaining dimensions, and the division must
  come out exact. At most one `-1` is allowed. When the elements
  already sit in row-major order without gaps — an array the
  program created, or a view that selects them contiguously —
  the result is a view sharing those elements; otherwise a fresh
  copy is made and the result never aliases `a`.
- `concat(a, b, axis)` joins two arrays of the same rank along
  `axis`: the result takes the summed length on `axis` and the
  operand lengths everywhere else, which must be equal. A
  strided operand (a `transpose` result, a step slice) is read
  through its recorded strides on the device backend — the
  join makes no copy (§19.3); on the host it is materialized
  first (an invisible dense copy).
- `flatten(a)` returns the elements of an array of any rank as a
  rank-1 array in row-major order — a view when the elements are
  contiguous, a copy otherwise (the same rule as `reshape` with
  one dimension). *Informative:* this matches NumPy's `ravel`,
  not NumPy's `flatten`, which always copies; NLang's name keeps
  the one-word spelling and the view-when-possible semantics.
- `transpose(a)` reverses the axes of an array of any rank, and
  `transpose(a, axes)` permutes them: `axes` is a rank-1 `int[]`
  naming each source axis once, in the order the result reads
  it. Both return views aliasing `a` — a transposed element
  write reaches the source (§4.10.9).
- `slice(a, starts, stops, steps)` is the function form of the
  slice subscript (§4.10.9): three rank-1 `int[]` arrays, one
  entry per axis, with the same normalization and the same view
  result.
- `broadcastTo(a, shape)` returns a view of `a` with the shape
  described by the rank-1 `int[]` `shape`: each target
  dimension must equal the source's or the source's must be 1
  (the size-1 axis repeats), and leading dimensions may be
  added. The repeated axes address one source cell each; a
  store through a repeated axis that spans more than one
  position raises `Exception` (§4.10.9), while size-1 repeated
  axes stay writable. Element reads, reductions and
  serialization see the repeated content.
- `contiguous(a)` materializes `a` to a dense row-major
  array: when `a` is already row-major contiguous — an array
  the program created, or a view whose elements sit in
  dense order (a full-row slice, any offset) — `a` itself is
  returned and the result aliases it (a write through the
  result reaches `a`); otherwise a fresh dense copy is made
  and the result never aliases `a`. The copy keeps the
  source's residency (§19.7): a device view lands a device
  array. *Informative:* this is the explicit form of what the
  kernels do invisibly — feeding a strided view to any kernel
  needs no copy, and `contiguous` is for when the caller
  wants its own dense array to keep, index or hand out.

```nlang
import io;
import tensor;
import tensor.kernel;

int main() {
    int[] shape = int[2];
    shape[0] = 2; shape[1] = 3;
    double[,] m = tensor.full(shape, 2.5);   // 2x3, every element 2.5
    int[] six = int[1];
    six[0] = 6;
    double[] flat = tensor.kernel.reshape(m, six);  // one dimension -> rank 1
    io.printLine(flat.length());                 // 6
    int[] inferred = int[2];
    inferred[0] = -1; inferred[1] = 2;
    double[,] rows = tensor.kernel.reshape(m, inferred);  // [-1, 2] -> [3, 2]
    io.printLine(rows.length());                 // 6
    return 0;
}
```

## 19.3 Elementwise Kernels and Reductions

- `add(a, b)`, `sub(a, b)`, `mul(a, b)` and `div(a, b)` apply
  the operator element by element and return an array of the
  operand element type. The two arrays broadcast (§19.3.1); a
  scalar second argument (`add(a, 0.5)`) applies to every
  element. Integer `div` by zero raises `DivByZeroException`
  (§8.3); `float` and `double` division follows IEEE, yielding
  Inf or NaN (§4.2).
- `exp(a)` and `log(a)` apply the mathematical function
  element by element (`e` raised to the element, natural
  logarithm) and return an array of the operand element type.
  They are declared for `float` and `double` only.
- `max(a, bound)` and `min(a, bound)` return a copy of `a`
  with every element clipped at `bound` (raised to the bound
  from below, lowered from above); the element type is the
  common type of the element and the bound.
- `sum(a)` returns the sum of all elements as the element type;
  the empty array yields the type's zero. `sum(a, axis)` sums
  along one axis and drops it from the shape: a rank-2 `(3, 4)`
  summed on axis 0 yields `(4,)`. The arm needs rank 2 or more
  (§19.5.1).
- `max(a)` and `min(a)` return the largest and smallest element
  as the element type; the empty array raises `Exception`
  (§8.3).
- `max(a, axis)` and `min(a, axis)` reduce along one axis and
  drop it from the shape, the symmetric arm of `sum(a, axis)`;
  `int` and `long` spell it `maxAxis(a, axis)` and
  `minAxis(a, axis)`, because over an int array the scalar
  second argument of `max(a, bound)` above is the clamp bound,
  never an axis. The named arms are declared for all four
  element kinds, so `float` and `double` may call
  `maxAxis(a, axis)` directly too. Like every axis arm of
  this family (§19.5.1), the arm needs rank 2 or more, and a
  zero-size source raises
  `Exception` — the scan has no first cell to start from. The
  fold seeds with the axis's first cell and replaces it only on
  a strictly greater (less) cell, so a leading NaN poisons the
  result while a later NaN never challenges it: NaN loses every
  comparison, the ordering law of §19.5.3, not numpy's
  propagate-NaN rule. Ties keep the earlier cell — which is
  what makes the fold agree with `argmax`'s first-wins index
  law (§19.5.2).
- `mean(a)` returns the arithmetic mean as a `double` for every
  element type; the empty array raises `Exception`.
- `dot(a, b)` returns the inner product of two equal-length
  arrays. The `int` and `long` overloads accumulate in 64 bits
  and return `long`; the `float` and `double` overloads return
  their own type. The empty array yields zero.

For rank-2 operands the elementwise kernels keep the operand
shape, and the reductions flatten over the elements in
row-major order. Views are ordinary operands: every kernel
reads through the view's own shape and strides — the
reductions and `dot` take a strided view (a `transpose`
result, a step slice) with no copy, and on the device
backend so do `matmul` and `concat` (§19.7). On the host,
`matmul` and `concat` materialize a strided operand first —
an invisible dense copy the program never sees. A dense
copy as a value is an explicit decision: `tensor.kernel.contiguous`
(§19.2) materializes a strided view on demand.

```nlang
import io;
import tensor;
import tensor.kernel;

int main() {
    double[] a = tensor.arange(0.0, 1.0, 0.25);    // 0.0 0.25 0.5 0.75
    double[] b = tensor.full(4, 2.0);
    double[] c = tensor.kernel.add(a, b);          // 2.0 2.25 2.5 2.75
    io.printLine(tensor.kernel.sum(c));                // 9.5
    io.printLine(tensor.kernel.dot(a, a));             // 0.875
    double[] e = tensor.kernel.exp(c);             // element-wise e^x
    double[] lo = tensor.kernel.max(a, 0.5);       // 0.5 0.5 0.5 0.75
    return 0;
}
```

### 19.3.1 Broadcasting

The two-array kernels pair elements by the right-aligned
broadcast rule, the same rule NumPy uses: ranks may differ —
the operand with fewer dimensions is padded with leading axes
of length 1 — and on each aligned axis the two lengths must be
equal, or one of them 1; the result takes the larger length on
every axis, and a size-1 operand axis repeats its single value.

import tensor.kernel;
```nlang
double[,] m = tensor.full([3, 4], 0.0);   // see §19.2 for dims
double[] bias = tensor.full(4, 1.0);
double[,] biased = tensor.kernel.add(m, bias);   // (3,4)+(4,): rows repeat
```

An axis pair that is neither equal nor 1 raises `Exception`
with both shapes (§19.6).

## 19.4 Matrix Kernels

`matmul(a, b)` returns the matrix product of two arrays. The
two matrix axes are the last two dimensions: `[aRows, aCols] *
[bRows, bCols]` yields `[aRows, bCols]`, and the inner
dimensions must match. Rank-3 operands and above are batched:
the dimensions before the two matrix axes form a batch grid,
and the two grids line up right-aligned the way §19.3.1 does
— a rank-2 operand is one matrix shared across the other
operand's batch. Batch axes must be equal, or one of them 1;
a size-1 axis stretches to the other side's length — the zero
corner included: a batch dimension of 0 stays empty against a
shared rank-2 matrix, there are no rows to repeat. Any other
pair raises `Exception` naming both shapes (§19.6). Rank-1
operands raise `Exception` — the product of
two vectors is `dot` (§19.3). The arithmetic follows the
language-wide rules (§4.2): `int` and `long` wrap around,
`float` and `double` follow IEEE. A strided operand (a
`transpose` result, a row slice) is read through its recorded
strides on the device backend — the product makes no copy
(§19.3); on the host it is materialized first (an invisible
dense copy).

import tensor.kernel;
```nlang
int[,] m = [[1, 2], [3, 4]];
int[,] t = tensor.kernel.transpose(m);   // [[1, 3], [2, 4]]
int[] f = tensor.kernel.flatten(m);      // [1, 2, 3, 4]
int[,] p = tensor.kernel.matmul(m, m);   // [[7, 10], [15, 22]]
int[,,] batch = [[[1, 2], [3, 4]], [[5, 6], [7, 8]]]; // batch of 2
int[,,] q = tensor.kernel.matmul(batch, m); // (2,2,2): q[0]=[7,10;15,22],
                                     //       q[1]=[23,34;31,46]
```

## 19.5 Example Layer

Six functions of the package form this example layer. Four
of them — `relu`, `softmax`, `sigmoid` and
`crossEntropyLoss` — are compositions written in NLang itself,
declared in the package root's `.n` file, readable and
modifiable like any library function (§3.9.4); they compose the
native kernels instead of adding new ones. `tanh` and
`reluGrad` are native kernels declared in `tensor.kernel`.
The six functions:

- `relu(a)` clips the array at zero from below
  (`max(a, 0)`), declared for `float` and `double` — an integer
  element has no activation semantics.
- `softmax(x)` exponentiates the shifted elements
  (`x - max(x)`, which keeps large inputs from overflowing
  `exp`) and normalizes by their sum; the result totals 1.
  The two-array form `softmax(x, axis)` reduces along an
  axis instead: for a rank-2 logit batch, `softmax(logits, 1)`
  softmaxes every row. The axis arm requires rank >= 2.
- `sigmoid(x)` is `1 / (1 + exp(-x))`, composed from the
  whole-array primitives.
- `tanh(x)` rides the vectorized tanh lane.
- `reluGrad(dOut, z)` is the ReLU gate backward: the gradient
  flows exactly where `z > 0` (`z = 0` gates off).
- `crossEntropyLoss(logits, labels)` computes the cross-entropy
  of one-hot `labels` against `softmax(logits)`:
  `-sum(labels * log(softmax(logits)))`. The formals are
  rank-1: a rank-2 batch flattens first (`flatten`, §19.2).

```nlang
import io;
import tensor;
import tensor.kernel;

int main() {
    double[] logits = [2.0, 1.0, 0.1];
    double[] labels = [1.0, 0.0, 0.0];
    double loss = tensor.crossEntropyLoss(logits, labels);
    io.printLine(loss);                    // ≈ 0.417 (soft target of argmax)
    double[] shifted = tensor.kernel.sub(logits, [1.0, 1.0, 1.0]);  // [1, 0, -0.9]
    double[] act = tensor.relu(shifted);                             // [1, 0, 0]
    io.printLine(act[2]);                  // 0 — clipped at zero
    return 0;
}
```

## 19.5.1 Array Arithmetic Operators

The arithmetic operators lower to the same kernels the
`tensor` package wraps — `a + b` on two numeric arrays is
`tensor.kernel.add(a, b)`, with the broadcasting rule of
§19.3.1 and the same element-kind rules. A scalar on either
side rides the scalar arms (`2 * x` is
`tensor.kernel.mulScalar(x, 2)`); `s - a` and `s / a` lower to
`tensor.kernel.rsubScalar` / `tensor.kernel.rdivScalar` (the
scalar sits on the left), `-a` to `tensor.kernel.neg`. Unary
minus, like every elementwise form here,
is declared for `int`, `long`, `float` and `double` only.
The operators require the package to be imported — any import
inside the package (`import tensor;`, `import tensor.kernel;`,
`import tensor.*;`, …) drives the lowering; they are spellings
of `tensor.kernel.*` calls, not a separate core surface.

```nlang
import tensor;

int main() {
    float[] a = tensor.arange(0.0f, 2.0f, 1.0f);   // 0 1
    float[] b = a * 2.0f - a;                   // [0, 1] again
    float[] c = 1.0f - a / 2.0f;
    a = a + b;
    float[,] m = float[2, 2];
    float[,] m2 = (m + m) * 2.0f;               // rank-2 broadcasts too
    return 0;
}
```

*Known limitations.* Compound assignment on arrays
(`a += b`) is not lowered — use the plain assignment with the
operator form. Element kinds `byte`/`ubyte` take no array
arithmetic. A rank-1 array with an axis arm is rejected across
the whole reduction family — `sum(v, 0)` and the
`max`/`min`/`maxAxis`/`minAxis` spellings raise `Exception`
pointing back at the full-reduction form (`sum(v)`, `max(v)`),
while `argmax(v, 0)` and `argmin(v, 0)` raise `Exception`
outright: that verb has no full-reduction form to fall back
on. A floating-point
subscript in an array store (`grid[3.0, j]`) is not converted —
index through an `int`.

## 19.5.2 Index and Comparison Primitives

The index surface removes the last per-element loops from
training and evaluation code — gathering each row's label
logit, locating a row's winner, counting the predictions that
match the truth.

Two index worlds are easy to conflate. The language's own
subscript positions (`a[-1]`, `s[-1]`, `li[-1]`, a slice's
scalar axis) wrap: a negative index counts from the end
(§4.10.6). The index cells of this package — `gather` and
`gather1d` cells, `takeAlongAxis` and `scatter` cells,
`oneHot` labels — are data payloads, not positions, and they
do not wrap: a negative cell is out of range. A reduction or
sort `axis` argument is an operation parameter rather than a
subscript position either: its valid range is `0` to rank-1,
so a negative axis is rejected (it does not wrap) and an axis
at or above the rank is rejected too.

- `gather(a, axis, indices)` takes one element per non-axis
  position: `indices` holds one entry per output element (its
  length equals the product of the dimensions other than
  `axis`), `indices[i]` names the axis position of the i-th
  non-axis position in row-major order, and the output drops
  the axis dim. For a rank-2 logit batch,
  `gather(logits, 1, labels)` reads `logits[i, labels[i]]`
  for every row — the label-gather spelling of a loss term.
  A rank-1 source degenerates to plain fancy indexing:
  removing the only axis leaves no positions to walk, so
  `gather(v, 0, indices)` returns `v[indices[i]]` with the
  length of `indices`. Views are ordinary operands —
  addressing rides the recorded strides.
- `gather1d(a, indices)` is that rank-1 selection as a primitive
  of its own: `indices` is an `int` array, one output element per
  index, and the result is a fresh contiguous array (a copy, not
  a view) with the length of `indices`. The language's subscript
  read `a[indices]` resolves to exactly this call (§4.10.5).
  Out-of-range indices raise `IndexOutOfBoundsException` naming
  the index and the range (these payload cells do not wrap), and
  empty
  indices over a non-empty source yield the empty result — the
  `gather` family's contracts unchanged. A strided view base is
  addressed through its recorded strides while the minted result
  stays contiguous. A source of rank different from 1 raises the
  catchable base `Exception`, naming `gather1d` and pointing back
  at `gather`.
- `argmax(a, axis)` and `argmin(a, axis)` return the int
  index array of the axis winners over the remaining dims,
  one index per non-axis position; ties keep the first along
  the scan, and all four element kinds are declared (`long`
  included). The winner follows the same seed-first fold as
  `max(a, axis)` (§19.3), NaN included: a leading NaN keeps
  its winner's index, a later NaN never takes the lead.
- `sort(a, axis)` and `argsort(a, axis)` sort each axis line
  independently in ascending order and return a new array of
  the same shape (`sort`) or the int32 permutation that would
  sort it (`argsort`). The sort is stable — equal elements keep
  their original relative order — and floats follow the numpy
  NaN rule: a NaN cell sorts to the end of the line. The rank-1
  spelling round-trips through `gather`: `gather(a, 0,
  argsort(a, 0))` is the sorted array; a higher-rank permutation
  is read per line with element indexing.
- `takeAlongAxis(a, axis, indices)` reads per matched axis
  line: `out[line, k] = a[line, indices[line, k]]`. The
  indices share the source's shape (`argsort`'s output feeds
  it directly — `takeAlongAxis(a, axis, argsort(a, axis))`
  is the sorted array at every rank), and every index is
  bounds-checked: out of range raises
  `IndexOutOfBoundsException` naming the index and the range
  (these payload cells do not wrap).
- `unique(a)` flattens row-major (any rank) and returns the
  sorted unique values as a rank-1 array; `uniqueCounts(a)`
  returns the aligned counts — the two agree cell for cell,
  and `sum(uniqueCounts(a)) == a.length()`. A NaN run dedupes
  to one trailing NaN; an empty array yields the empty result.
- `eq(a, b)` compares two arrays of the same element kind
  elementwise (the broadcasting rule of §19.3.1 applies) and
  returns the int 0/1 array; floats follow IEEE `==` — NaN
  compares unequal to everything.
- `oneHot(labels, n)` maps a rank-1 int label array to the
  float `[len, n]` array with a one at each row's label — the
  target spelling of a classifier's training step.

### 19.5.3 Comparison Operators and Masks

On numeric-element arrays (`int`, `long`, `float`, `double`)
the six comparison operators are elementwise: `==`, `!=`, `>`,
`>=`, `<`, `<=` compare cell by cell (the broadcasting rule of
§19.3.1 applies, and either side may be a scalar) and produce
an `int` 0/1 mask — the same mask type `eq` produces, so
`tensor.kernel.sum(a > 0)` counts the positive cells and
`where` consumes the masks directly. Floats follow IEEE
ordering: NaN is false in every ordered comparison and in
`==`, true in `!=`. Arrays of non-numeric element kinds keep
the identity comparison for `==`/`!=` (two names for the same
array compare true), and `a == null` stays the null check —
neither form lowers to a mask.

```nlang
import tensor;
import tensor.index;

int main() {
    float[] f = tensor.arange(0.0f, 3.0f, 1.0f);
    int[] pos = f > 0.0f;              // [0, 1, 1] mask
    float[] relu = tensor.index.where(pos, f, 0.0f);
                                       // the relu spelling
    return 0;
}
```

### 19.5.4 Where and Scatter

- `where(mask, x, y)` selects per element: a nonzero mask
  cell picks `x`, a zero cell picks `y` — the relu idiom is
  `where(f > 0.0f, f, 0.0f)`. The mask must be an `int` or
  `long` array (the comparison operators' output); `x` and
  `y` are arrays of one shared element kind or scalars, and
  the three operands broadcast together (§19.3.1). The
  result's element kind is `x`/`y`'s kind.
- `scatter(a, axis, indices, values)` is the write twin of
  `gather`: per position it writes
  `out[position][indices[i]] = values[i]`, one value per
  index, and returns a NEW array (`a` is unchanged — value
  semantics, like every tensor function). `values` may be an
  array (its length rides the index count) or a scalar
  (broadcast to every written cell). An out-of-range index —
  negative or past the end, either bound — raises
  `IndexOutOfBoundsException`; these payload cells do not wrap.
- `scatterAdd(a, axis, indices, values)` is the accumulate
  twin: per position it adds
  `out[position][indices[i]] += values[i]`, and duplicate
  indices ACCUMULATE — every contribution lands, which the
  gradient spellings need (an embedding's backward pass adds
  one contribution per token occurrence, never last-write).
  Value semantics like `scatter`; the same out-of-range raise.
- `scatterAddInto(a, indices, values)` is the in-place
  accumulation on a rank-1 array — the gradient-buffer
  spelling; the adds land in `a`'s own cells, everything else
  matches `scatterAdd`. Under a device backend the float
  accumulation order is nondeterministic at the ULP level when
  indices collide (the atomics' contract; PyTorch documents
  the same) — sums of small integers stay exact.

The language's fancy-index assignment lowers onto the same
write path in place: on a rank-1 numeric array,
`a[indices] = values` (values an array or a scalar) mutates
`a`'s own cells — `indices` is a position list: every index
cell names one position to write. The assignment raises the same
`IndexOutOfBoundsException` for an out-of-range index, and a base of
rank different from 1 raises the catchable base `Exception`, pointing
back at `tensor.index.scatter`. Its
read twin is the subscript read `a[indices]`, which resolves
to `gather1d` (§4.10.5, §19.5.2). The comparison operators'
0/1 output is itself a position list under both forms:
`a[a > 0]` reads the cells at positions 0 and 1 (each of them as
many times as it occurs among the index cells), not the nonzero
cells — predicate
selection spells through `where` (read) or the scatter family
(write), and a permutation like `argsort` is the position list
the subscript forms want.

The slice l-value forms write through views with
`tensor.index.assignInto` (the slice-assign statement, and the compound
`m[sel] += v` family: read view, elementwise op, write the view
back — base and items evaluated once, a broadcast-compatible
value rides the op's shape rule). See the array chapter's slice
section for the mixed slice+integer items and the array-valued
item's place outside the view family.

```nlang
import tensor;
import tensor.kernel;
import tensor.index;

int main() {
    int[] a = tensor.arange(0, 6, 1);
    int[] idx = int[2];
    idx[0] = 5; idx[1] = 0;
    int[] scattered = tensor.index.scatter(a, 0, idx, 42);
                                       // [42, 1, 2, 3, 4, 42]
    a[idx] = 42;                       // in place: same cells
    int[] zeroed = tensor.index.where(a > 4, a, 0);
                                       // mask select
    float[,] logits = tensor.full([2, 3], 0.0f);
    int[] labels = int[2];
    labels[0] = 2; labels[1] = 0;
    float[] picked = tensor.kernel.gather(logits, 1, labels);
                                       // logits[i, labels[i]]
    int[] pred = tensor.kernel.argmax(logits, 1);
                                       // per-row winner
    int hits = tensor.kernel.sum(tensor.kernel.eq(pred, labels));
                                       // matching rows
    float[,] hot = tensor.kernel.oneHot(labels, 3);
                                       // [len, 3] one-hot rows
    return 0;
}
```

The language's slice assignment lowers onto the accumulate-free
write half: `m[0:2, 1:3] = v` writes `v` over the slice view's
cells (the view's strides route each write to the owning record).
The value broadcast-covers every cell (scalar) or is
broadcast-compatible with the view's shape (array: each aligned
dimension equal or one of them 1; the rank stays exact) — anything
else raises `Exception`.
A broadcast-axis view is read-only: the assignment raises instead
of writing through the fold. Under a device backend the writes
land on the owner's buffer through the stride-aware kernel.

## 19.6 Error Behavior

Every tensor failure is a catchable value of the `Exception`
family (§8.3). A `null` array argument raises
`NullPointerException`. A negative creation length, or an
element count past the creation bound of §4.10, raises
`IndexOutOfBoundsException` at the creation site; a negative
`reshape` dimension (other than the single inferred `-1`)
raises the same class. `arange` checks its
element count before creating and raises `Exception` when the
progression would exceed the bound. A zero `arange` step, or one that
cannot advance toward `stop`, raises `Exception`. A broadcast
mismatch in a two-operand kernel, a `reshape` shape whose
length misses the target rank, whose product misses the
element count, or whose `-1` inference divides unevenly, a
`transpose` permutation that misses or repeats an axis, a
`broadcastTo` target a source shape cannot fill, a `sum`,
`maxAxis`, `minAxis`, `argmax`, `argmin`, `sort`, `argsort`,
`takeAlongAxis` or `scatterAdd` axis outside the array's rank,
a `slice`
list whose length misses
the rank, a `concat` whose operands disagree on rank or on the
non-axis dimensions, and `max`, `min`, `maxAxis`, `minAxis`,
`argmax`, `argmin`, `mean`, `sort`, `argsort`, `takeAlongAxis`
or `scatterAdd` on a zero-size source all raise `Exception`; the shape
and length mismatch
messages name both sides, and the axis messages name the axis
and the rank. A `gather` or `takeAlongAxis` index outside the
axis range, a `oneHot` label outside the class range, or a
`scatter`, `scatterAdd` or `scatterAddInto` (and a fancy-index
assignment) writing through an out-of-range index raises
`IndexOutOfBoundsException` naming the index and the
range; a `gather` index count that misses the non-axis position count
raises `Exception`. A `gather` whose gather axis is a zero
dimension raises `Exception`; a zero-size source whose gather
axis is nonzero gathers an empty result (its non-axis position
count is zero). A `uniform` call whose `low` exceeds its
`high` raises `Exception`. A slice assignment whose value is not
broadcast-compatible with the view's shape, or whose view is read-only
(a broadcast axis), raises `Exception`; without the tensor package the
statement is a compile-time error.

*Informative:* the diagnostics read like
`tensor.kernel.matmul: shape mismatch (2x3 vs 2x2)` for
`matmul` and
`tensor: shape mismatch (2x3 vs 2x2)` for the elementwise
kernels.

> Implementation note. The kernels run as native code in
> `nlang_tensor.dll`, reading and writing the array payloads
> through pinned views, so one kernel call replaces an entire
> interpreter loop. *Informative:* measurements on the shipped
> build put elementwise `add` at roughly 49× the hand-written
> loop and `dot` at roughly 117×; the figures describe the
> current implementation, not a promise of the language.

## 19.7 Device Backends

The kernels can run on an accelerator. The language is
unchanged — the same programs, the same arrays, the same
results — and the device is a deployment detail, not a
program detail. This section fixes how the device is chosen,
which arrays live on it, and what a deployment ships.

### Selection

`nvm` names the backend with `--tensor-backend`
(documented on the [nvm page](../../cli-tools/nvm.md)):

```
nvm --tensor-backend cuda app.npkg
```

The same value can be set with the environment variable
`NLANG_TENSOR_BACKEND`; the flag overrides the variable. The
accepted values are `cpu`, `cuda`, `auto`, and `mirror`.

The default is `auto`. `auto` probes the installed device
backends and uses the first one whose driver comes up; if none
is present it falls back to `cpu` without a message. A shipped
build therefore runs everywhere: on a machine with a GPU the
kernels accelerate, on a machine without one they run on the
host, and the program is unchanged. Selecting `cuda` when the
CUDA plugin is absent is an error, not a fallback — naming a
backend you expect and silently running on the host would be a
lie. The same rule applies to a plugin that is present but
fails to come up: `auto` reports one line on the error stream
and continues on `cpu`, because a broken installation is worth
one report. `mirror` is a host-side test backend: it exercises
every device path over ordinary host memory, so the device code
can be accepted on a machine with no GPU. `cpu` always runs the
host path.

`tensor.device.backend()` reports the active backend by name
(`"cpu"`, `"cuda"`, or `"mirror"`), and `tensor.device.deviceCount()`
reports how many devices it has: none on `cpu`, one on `mirror`,
the CUDA count on `cuda`. Together they let a program state its
own device choice; `deviceCount()` is also the bound for the
device a stream is created on.

### Where arrays live

When a device backend is active, the four numeric element
kinds (`int`, `long`, `float`, `double`) created by the
language follow the device (§4.10.2): `float[3]`, `Array(dims)`,
and the tensor creation family all mint device-resident arrays.
`byte` and `ubyte` arrays never leave the host — they are the
I/O buffer domain (file and network payloads), and a device
pointer there would be a foreign dereference.

Arrays move on request, not on accident. `tensor.device.toDevice(a)`
lands a copy on the active device and `tensor.device.toHost(a)` lands
one back; an operand already on the target is returned as-is, so
both are safe to call unconditionally. Inside a stream scope the
spelling that omits the device follows that scope's device. The
device-spelled `tensor.device.toDevice(a, device)` lands the copy on a
named device: a host operand uploads, a device operand crosses
devices — a direct peer copy where the hardware allows it, staged
through pinned memory otherwise — and the device id must stay
below `deviceCount()`, a foreign one raising. A view's `toDevice`
materializes the view's elements into the device copy. A kernel
whose operands disagree on residency raises `Exception`, naming
both sides — the device side carries its id — and the fix:

```
tensor: operands on different devices (cuda:0 vs host);
        move them with tensor.device.toDevice/toHost
```

### Reading and writing a device array

Subscripting a device array reads and writes one element per
access, transferring that element across the device boundary
each time. This is the same semantics as `tensor[0]` on a
PyTorch or CuPy array — a transparent element access, not a
copy of the whole array. Printing or serializing a device array
transfers the payload once, in a single block, not element by
element.

*Informative:* a hot loop that indexes a device array one
element at a time pays a transfer per index. Express the loop as
a tensor kernel instead (`tensor.kernel.add`, `tensor.kernel.sum`, …) and the
data moves once. Element-level subscripts are for the
interactive and I/O edges of a program, not for the inner loop.

### Execution model

Device work is asynchronous: the tensor operations enqueue
kernels on the device and return without waiting for them to
finish, so a chain of device operations pipelines instead of
paying a wait per operation. Bulk transfers (a whole-array
staging or a `toHost`/`toDevice` block) run on a second stream
and overlap the compute stream's already-enqueued kernels, with
an event handshake keeping the two streams ordered. The results
are guaranteed complete at every point where the program can
observe them — reading or writing an element, printing or
serializing, `tensor.device.toHost` and `tensor.device.toDevice`, and the
scalar reductions (`tensor.kernel.sum`, `tensor.kernel.dot`, `tensor.kernel.max`,
`tensor.kernel.min`, `tensor.kernel.mean`) — and each of these waits for the
device work enqueued so far. A program cannot observe a
half-finished device array. Device memory is stream-ordered
(`cudaMallocAsync`/`cudaFreeAsync` under the hood): an
allocation or a release is ordered inside the stream like any
kernel, same-stream reuse is safe by the driver's own
serialization, and the memory stays resident across
synchronizations.

The device errors the language raises — an integer division by
zero, a negative `gather` index, an out-of-range `oneHot` label —
are raised at the operation itself, exactly as on the host.
Faults detected while the device runs its kernels (an illegal
access, for example) surface at the next observation point rather
than at the operation that caused them — the device backend keeps
the failure in a sticky register and every observation point
drains it as data before its own work, so the fault cannot be
lost; see the known limitations below. The same contract covers
the device's own resource failures: a device out-of-memory
condition raises at the allocation, and the garbage collector's
release path never throws — a release failure parks sticky and
surfaces at the next observation point.

### Stream orchestration

The execution model above pipelines operations on one device
stream. Independent chunks of work can go further and run
concurrently: the stream orchestration primitives give a program
explicit, scoped control over which stream each operation lands
on.

import tensor.device;
```nlang
int s = tensor.device.streamCreate();   // a new stream handle
tensor.device.streamPush(s);            // ops enqueue on s from here
//...work enqueued on the chunk stream...
tensor.device.streamPop();              // back to the surrounding stream
tensor.device.streamJoin(s);            // the main stream waits for s
tensor.device.streamDestroy(s);         // release the handle
```

`streamPush`/`streamPop` nest like braces: everything enqueued
between them lands on the pushed stream, and the bottom of the
nesting is the main stream. A `streamPop` without a matching
`streamPush` raises. `streamJoin` orders the handoff: after it,
the main stream's operations see everything the joined stream
wrote, so consuming a chunk's output after joining is race-free.

On a backend with more than one device, the creation can name the
device the stream is taken on: `tensor.device.streamCreate(device)`. The
handle carries that device, and pushing it routes the arrays the
scope creates to that device. Computation follows the operands:
inside a pushed scope, operands living on that device carry the
kernel to it, and an operand still living on a foreign device
raises `Exception` on the spot, naming the sides and the fix —
`tensor.device.toDevice(a, device)` moves it across.
`tensor.device.deviceCount()` reports the bound — `0` on `cpu`, `1` on
`mirror`, the CUDA count on `cuda` — and a foreign device raises;
device `0` is nameable on every backend, `cpu` included. The
created handle names a stream of its own on that device, distinct
from that device's main stream — the main stream keeps its own
name, handle `0`, everywhere: pushing `0` routes a scope to device
`0` running on the main stream, and on `cpu` and `mirror` every
in-range creation returns that same `0`. The spelling that omits
the device keeps its meaning: the stream is created on the device
of the scope it is created from, which is device 0 on the main
stream.

Random draws stay coherent under concurrency: inside a push
scope, `tensor.uniform` takes a private, non-overlapping window
of the global random sequence, fixed at the moment the call is
made (program order, not execution order) — chunks never draw
each other's numbers. Uniforms drawn on the main stream (outside
any push scope) ride that sequence directly. The engine starts
from an arbitrary seed each run; `tensor.seed(s)` pins it — a
seeded program replays the same draws, on the main stream and in
every push scope alike, on every run.

On the `cpu` and `mirror` backends every in-range stream call
succeeds and does nothing — the device-bound check joins what the
spellings already share everywhere: the same program text, the
same draws, the same result on every backend, and the same
`deviceCount()` refusal — only the wall clock differs.
`examples/mc_streams` estimates π with four concurrent streams
on this surface, and `tests/bench/mc_streams_torch_bench.py`
compares its wall time against a PyTorch spelling of the same
workload.

`examples/mnist_mlp/mnist_ddp.n` exercises the same stream and
device surface across two devices: the MNIST perceptron's
mini-batches split one shard per device, the parameters cross over
with the device-spelled `tensor.device.toDevice`, and the shard gradients
rejoin by mean before the update — a machine below two devices
gets a reasoned skip, not a failure (the guard is the device count
`tensor.device.deviceCount()` reports).

### Deployment

The CUDA backend is a plugin: `nlang_tensor_cuda.dll` beside
`nlang_tensor.dll` in the native directory. The Windows release
package ships both files, so one installed artifact serves both
machine classes: on a machine with a CUDA driver the default
`auto` brings the backend up and runs there; on a machine without
a GPU, or with the plugin omitted, the same package runs on `cpu`
with no further configuration. The host runtime never links the
GPU driver, so a build without the plugin runs identically on a
machine without a GPU.

The backend contract is device-agnostic: a future accelerator
(ROCm/HIP, for example) plugs in by shipping a sibling plugin
DLL — a dynamic-link library — against the same contract, with no
change to the core.

### Cross-backend agreement

The device path raises the same exception classes with the
same message text as the host path — a `DivByZeroException` in
an integer division, an `IndexOutOfBoundsException` for a
gather index — so a `catch` written for the host reads the same
on the device. Floating-point results may differ in the last
digit between backends (the host and device use different
reduction orderings); a program that asserts exact equality
across backends is asserting on an implementation detail.

### Known limitations

* A fault detected while the device runs its kernels (an illegal
  access, for example) is reported at the next observation point,
  not at the operation that caused it — deferred attribution, the
  same tradeoff the mainstream device stacks make; the sticky
  register drains as data at every observation point, so the fault
  cannot be lost. In the narrow case where such a fault is followed
  only by output (printing) with no further tensor operation, the
  output can be wrong instead of raising.
