// destructuring
var a, b = [10, 20]
print(a, b)
a, b = b, a
print(a, b)
var x = 1
var y = 2
x, y = y, x + 10
print(x, y)
var pair = [7, 8]
var [p, q] = pair
print(p, q)
def make_pair() { return [3, 4]; }
var [m, n] = make_pair()
print(m, n)
var player = {"name": "hero", "hp": 42}
var {name, hp} = player
print(name, hp)
var nested = [1, [2, 3]]
var [n1, [n2, n3]] = nested
print(n1, n2, n3)
// for patterns
for i, v in enumerate(["a", "b"]) { print(i, v); }
var scores = {"ann": 5, "bob": 9}
for k, v in scores { print(k, v); }
for k, v in scores.items() { print(k, v); }
for pair2 in [[1, 2], [3, 4]] { print(pair2[0] + pair2[1]); }
// comprehensions
print([e * 2 for e in [1, 2, 3, 4] if e > 2])
print([k for k, v in scores if v > 5])
print({e: e * e for e in [1, 2, 3]})
print([i * 10 + j for i in [1, 2] for j in [10, 20] if j > 10])
// named arguments and kwargs
def spawn(kind, x = 0, y = 0, hp = 10, **opts) {
    print(kind, x, y, hp, opts);
}
spawn("enemy", hp = 33, y = 7, x = 1)
spawn("boss", 5, speed = 2, flying = true)
def greet2(name = "world", punct = "!") { return "hi " + name + punct; }
print(greet2(punct = "?", name = "SPS"))
// short lambda
var dbl = x -> x * 2
print(dbl(21))
print(map([1, 2, 3], x -> x + 100))
print(sortBy(["bb", "a", "ccc"], s -> len(s)))
// augmented assignments
var bits = 12
bits &= 10
print(bits)
bits |= 3
bits ^= 1
bits <<= 2
bits >>= 1
bits **= 2
print(bits)
var pw = 2
pw **= 10
print(pw)
// ++ and --
var c = 5
print(c++)
print(c)
print(++c)
c--
print(c)
var arr = [0]
print(arr[0]++)
print(arr[0])
class Counter { var n = 10; }
var cnt = Counter()
print(cnt.n++)
print(++cnt.n)
// generators (eager)
def signs(n) {
    var i = 1;
    while i <= n {
        yield i * 10;
        i += 1;
    }
}
for v in signs(3) { print(v); }
def two() { yield 1; yield 2; }
print(len(two()))
for w in two() { print(w); }
var g = signs(2)
print(next(g), next(g), next(g))
