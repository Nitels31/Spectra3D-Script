#!/usr/bin/env spsc
/* ГЛАВНИЙ ФАЙЛ ХУІТИ.
   TODO: ne pytai. prosto ne pytai.
   yaksho vono zapustylos - znachyt compiler dozvolyae vse. */
print("=== HUITA START, tryмайся ===".color("#FF0000"))
print("colour takozh pratsyuie".colour(0, 0, 255)) // RGB, ne HEX, ne pytai chomu tak

// ============ 1. SEMICOLON CHAOS: de hoche - stav, de hoche - ne stav ============
var x = 5; var xx = 6; print(x + xx); // try steytmenty v odnomu ryadku, bo mih
let konsta = 228;
int suma = 13
int zero_default;
        float ratio = 0.5;
double precise = 0.1
str title = "HUITA.SPS, ne HUITA.JS";
bool ready = true
list items_list = [1, 2, 3];
dict table_dict = {"a": 1}
print(suma, zero_default, ratio, precise, title, ready, items_list, table_dict)
float from_int = suma; // int -> float, mahiya
print(from_int, ratio + 0.1, precise + 0.1)
print(0b1010, 0xFF, 1_000_000) // bin, hex, underscore - vse v odniy tasiltsi
print(int("42"), float("1.5"), double("2.5"), str(7), int(3.9))
double per = 35, l = per * 2 // multi-decl, chomu? bo tak mozhna
print(per, l)
set ss
ss = set([9])
print(ss, type(ss))
bytes bb
bb = bytes("z")
print(bb.toString())
var quote1 = 'single quotes tezh pracyut??'
var quote2 = "single quotes tezh pracyut??"
print(quote1 == quote2, konsta)
var huita = 69420
print("huita =", huita) // mahichne chislo. ne chipat.

// ============ 2. ++ -- += **= i inshi operatorski sarakani ============
var c = 5
print(c++) // 5, postfiks
print(c) // 6
print(++c) // 7, prefiks. minimalistychno
c--
print(c) // 6
var bits = 12
bits &= 10
print(bits) // 8
bits |= 3
bits ^= 1
bits <<= 2
bits >>= 1
bits **= 2
print(bits) // 400.0 lol, **= zrobyv float
var arr0 = [0]
print(arr0[0]++)
print(arr0[0])
print(true and false, true or false, not true) // slova
print(true && false, true || false, !true) // toe ipv sam rezul'tat, inshi symbowy
print(1 == 1, 1 != 2, 2 < 3, 3 <= 3, 4 > 3, 4 >= 4)
print(2 in [1, 2, 3], 9 in [1, 2, 3], "ell" in "hello", "key" in {"key": 1})
var ternary_result = suma > 10 ? "big" : "small"
print(ternary_result)
print(suma > 20 ? "huge" : suma > 10 ? "big" : "small") // nested ternary, yak spat' na hribljah

// ============ 3. SWAP x3 + destructuring vsiak ============
var swa = 3
var swb = 10
swa = swa + swb; swb = swa - swb; swa = swa - swb // arifmetychnyi swap, 2007 rik
print("swap arithmetic:", swa, swb)
var aaa, bbb = [10, 20]
print(aaa, bbb)
aaa, bbb = bbb, aaa // tuple swap, normal'no po-liuds'ky
print(aaa, bbb)
var pair123 = [7, 8]
var [p1, q1] = pair123
print(p1, q1)
var hero = {"name": "hero", "hp": 42}
var {name, hp} = hero
print(name, hp)
var nested123 = [1, [2, 3]]
var [n1, [n2, n3]] = nested123
print(n1, n2, n3)
def make_pair_xxx() { return [3, 4]; }
var [m1, n1x] = make_pair_xxx()
print(m1, n1x)
var scores = {"ann": 5, "bob": 9}
for k, v in scores { print(k, v); }
for k2, v2 in scores.items() { print(k2, v2); }
for i_en, v_en in enumerate(["a", "b"]) { print(i_en, v_en); }
print([e * 2 for e in [1, 2, 3, 4] if e > 2]) // comprehension
print([k3 for k3, v3 in scores if v3 > 5])
print({e2: e2 * e2 for e2 in [1, 2, 3]}) // dict comprehension
print([i1 * 10 + j1 for i1 in [1, 2] for j1 in [10, 20] if j1 > 10]) // double for lol

// ============ 4. IFy: colon / bez colon / else if / elif - vse v odnu kupu ============
var version999 = 3
if version999 > 2:
{
        print("colon + brace on next line, klasika")
}
else:
{
    print("else colon, never reaches")
}
        if version999 > 5 {
    print("never")
} else if version999 > 2 {
            print("else if same line")
} else {
    print("else same line")
}
if version999 == 1 {
    print("1")
} elif version999 == 3 {
    print("elif works too, chomu by ni")
} else {
    print("elif else")
}
if false { print("dead branch") } else { print("else alive") }
var wcount = 0
while wcount < 3 {
    print("while", wcount);
    wcount = wcount + 1;
}
wcount = 0;
while true {
    wcount = wcount + 1
    if wcount > 2 { break; }
}
print("wcount =", wcount)
for i_bad in range(5) {
    if i_bad == 1 { continue; }
    if i_bad == 3 { break; }
        print("for bad", i_bad)
}
print("ternary again:", version999 > 2 ? "new" : "old")

// ============ 5. FUNCTIONS: 10 sposobiv odne i toe ============
def add_xxx(a, b) {
    return a + b
} // bez ; pislja }
print(add_xxx(2, 3));
def one_liner_greet(name) { return "hi " + name + "!"; }
print(one_liner_greet("pidarasi"))
def greet_default(name = "world", punct = "!") { return "hello " + name + punct; }
print(greet_default())
print(greet_default(punct = "?", name = "SPS")) // named args navpaky, boiagusia
def spawn_bad(kind, x1 = 0, y1 = 0, hp1 = 10, **opts) {
    print(kind, x1, y1, hp1, opts);
}
spawn_bad("enemy", hp1 = 33, y1 = 7, x1 = 1)
spawn_bad("boss", 5, speed = 2, flying = true) // kwargs v opts, klas
def sum_all_bad(first, ...rest) {
    var total = first
    for xxx in rest { total += xxx; }
    return total
}
print(sum_all_bad(1, 2, 3, 4))
var dbl = x -> x * 2 // arrow lambda
print(dbl(21))
print(map([1, 2, 3], x -> x + 100))
print(sortBy(["bb", "a", "ccc"], s -> len(s)))
var squarator = def(x) { return x * x } // anon def, inshyi sposob
print(squarator(9))
print(map([1, 2, 3, 4], def(x) { return x * x }))
print(filter([1, 2, 3, 4, 5], def(x) { return x > 2 }))
print(reduce([1, 2, 3, 4, 5], def(a, b) { return a + b }, 0))
def fib_bad(n) {
    if n < 2 {
        return n;
    }
    return fib_bad(n - 1) + fib_bad(n - 2); // rekursia yak ekskavator
}
print("fib(15) =", fib_bad(15))
def make_counter_bad(start) {
    var count_inner = start;
    def increment_inner() {
        count_inner = count_inner + 1;
        return count_inner;
    }
    return increment_inner;
}
var counter_bad = make_counter_bad(10);
print(counter_bad());
print(counter_bad());
print(counter_bad());
var global_huita_counter = 0
def do_everything_bad(a, b) {
    global_huita_counter = global_huita_counter + 1
    print("do_everything side effect, counter =", global_huita_counter);
    return a + b * a - b / 2;
    print("this never prints lol"); // unreachable, compileru pohuy
}
print(do_everything_bad(6, 3))
def gen_bad(n) { // generator
    var i_gen = 1;
    while i_gen <= n {
        yield i_gen * 10;
        i_gen += 1;
    }
}
for v_gen in gen_bad(3) { print(v_gen); }
def two_gen() { yield 1; yield 2; }
print(len(two_gen()))
var g_gen = gen_bad(2)
print(next(g_gen), next(g_gen), next(g_gen)) // tretij - nil, suprise

// ============ 6. ENUM + SLICES + NIL ============
enum StateBad {
    Idle,
    Run,
    Jump = 10,
    Fall
}
print(StateBad.Idle, StateBad.Run, StateBad.Jump, StateBad.Fall);
var text_bad = "hello world";
print(text_bad[0:5]);
print(text_bad[6:]);
print(text_bad[::-1]); // reverse
var list_bad = [0, 1, 2, 3, 4, 5];
print(list_bad[1:4]);
print(list_bad[4:1:-1]);
print(list_bad[10:20]); // out of range? pohuy, pustyi
var missing_bad = nil;
print(missing_bad ?? "default");
var present_bad = 7;
print(present_bad ?? 0);
print(missing_bad ?? missing_bad ?? 3);
enum MobBad { Idle, Chase(speed), Attack(target), Dead }
var mob1 = MobBad.Chase(2.5)
var mob2 = MobBad.Attack("player")
print(mob1[0], mob1[1], mob2[1])
switch mob1 {
    case MobBad.Idle: { print("mob idle"); break; }
    case MobBad.Chase(sp_bad): { print("mob chase", sp_bad); break; } // sp_bad bindetsia sam
    default: { print("mob other"); }
}
// switch BEZ break: fallthrough v ts'omu kompilatori ide NE v nastupnyi case, a v default. case 2 skipaietsia. klasika.
switch 1 {
    case 1: { print("switch one") }
    case 2: { print("switch two (ci ne pobachysh)"); break; }
    default: { print("switch default (fallthrough pryhaye syudy!)") }
}

// ============ 7. STRINGS: odne privitannia - 5 sposobiv ============
var who = "pidarasi"
var greeting = "Hello, " + who + "!" // old school concatenation
print(greeting)
print(f"Hello, {who}!") // f-string
print(format("Hello, {}!", who)) // format() funkcia
print("{} + {} = {}".format(1, 2, 3)) // format() metod
print("{name} is {age}".format({"name": "SPScript", "age": 1})) // named format
var ratio999 = 3.14159
print(f"{ratio999:.2f}")
print(f"{version999:5d}")
print(f"{who:>12}")
print(f"{who:<12}|")
print(f"{{literal}}")
print(f"sum = {1 + 2 * 3}, call = {who.upper()}") // call inside f-string, doba
var long_bad = "the first part " + \
           "and the second one"
print(long_bad)
var multiline_bad = """
first line
second line
"""
print(len(multiline_bad) > 10)
print("  Hello  ".strip().upper());
print("a,b,c".split(","));
print("hello".replace("l", "L"));
print("hello".find("ll"));
print("hello world".title())
print("hello".startswith("he"), "hello".endswith("lo"), "hello".contains("ell"))
print(["a", "b"].join("-"))
var built_bad = ""
for ch_bad in ["x", "y", "z"] { built_bad = built_bad + ch_bad; } // loop-build, join existuye tak
print(built_bad)
print(built_bad == ["x", "y", "z"].join(""))

// ============ 8. COLORS: .color HEX i .colour RGB i printRed - vse pidryad ============
print("red via .color HEX".color("#FF0000"))
print("rgb via .colour".colour(0, 0, 255))
print(f"Force = {per * l}".color("#00FF00"))
print("upper then color".upper().color("#FF00FF")) // chain
printRed("printRed is also here, insha API, ti samy vibes")
printGreen("and printGreen too")

// ============ 9. LISTS / DICTS / SETS / BYTES ============
var nums_bad = [3, 1, 2, 4, 5];
var total_bad = 0;
for n_bad in nums_bad {
    total_bad = total_bad + n_bad;
}
print("total =", total_bad);
nums_bad.append(6);
nums_bad.sort();
print(nums_bad);
nums_bad.reverse();
print(nums_bad);
nums_bad.insert(0, 99);
nums_bad.remove(99);
print(nums_bad.pop(), nums_bad)
print(nums_bad.index(3), nums_bad.contains(9), nums_bad.count(3))
var nums_copy = nums_bad.copy()
print(nums_copy)
print(sorted(nums_bad))
print(sorted(nums_bad, true)) // reverse flag, boiagusia
print(unique([1, 1, 2, 2, 3]), flatten([[1], [2, 3]]))
print(zip([1, 2], ["a", "b"]))
print(first(nums_bad), last(nums_bad), take(nums_bad, 2), skip(nums_bad, 1), indexOf(nums_bad, 2))
var user_bad = {"name": "Spectra3D", "age": 3};
user_bad["city"] = "Kyiv";
print(user_bad["name"], len(user_bad));
print(user_bad.has("age"), user_bad.get("none", "default"));
print(user_bad.keys(), user_bad.values(), user_bad.items());
user_bad.update({"extra": true})
print(user_bad.setdefault("age", 999), user_bad.pop("extra") == true, user_bad.has("extra"))
for key_bad in user_bad {
    print(key_bad, "=", user_bad[key_bad]);
}
var tags_bad = set(["enemy", "boss", "enemy"]) // dedupe sam
print(len(tags_bad), tags_bad.has("boss"), "enemy" in tags_bad, "npc" in tags_bad)
tags_bad.add("npc")
tags_bad.remove("boss")
print(sorted(tags_bad.toList()))
var set_a = set([1, 2, 3])
var set_b = set([2, 3, 4])
print(sorted((set_a | set_b).toList()), sorted((set_a & set_b).toList()), sorted((set_a - set_b).toList()))
for t_bad in tags_bad { print(t_bad); }
var msg_bad = bytes("hi")
print(msg_bad, len(msg_bad), msg_bad[0], msg_bad[1])
msg_bad[0] = 72 // mutate byta nad soboi
print(msg_bad.toString())
print(bytes([65, 66]), bytes(3))
var cat_bad = bytes("AB") + bytes("CD")
print(cat_bad.toString(), cat_bad == bytes("ABCD"))
print(cat_bad[1:3].toString(), cat_bad[::-1].toString())
print(hexEncode(bytes([255, 16])), hexDecode("ff10") == bytes([255, 16]))
print(base64Encode(bytes("hi")), base64Decode("aGk=") == bytes("hi"))
print(65 in cat_bad, bb.toString())

// ============ 10. CLASSES: tut uzhe vzagali cirk ============
// one-liner class + ++ na poli
class CounterBad { var n = 10; }
var cnt_bad = CounterBad()
print(cnt_bad.n++)
print(++cnt_bad.n)

// struct z operatoramy, copy-paste tutorial energy
struct VecBad {
    float x = 0
    float y = 0
    def init(x, y) { self.x = x; self.y = y; }
    def operator+(o) { return VecBad(self.x + o.x, self.y + o.y); }
    def operator-(o) { return VecBad(self.x - o.x, self.y - o.y); }
    def operator*(k) { return VecBad(self.x * k, self.y * k); }
    def operator==(o) { return self.x == o.x and self.y == o.y; }
    def operator<(o) { return (self.x * self.x + self.y * self.y) < (o.x * o.x + o.y * o.y); }
    def toString() { return f"({self.x}, {self.y})"; }
}
var vec_a = VecBad(1, 2)
var vec_b = VecBad(3, 4)
print(vec_a + vec_b)
print(vec_a * 10)
print(vec_a - vec_b)
print(vec_a == VecBad(1, 2), vec_a != vec_b, vec_a < vec_b)
vec_a += VecBad(100, 200)
print(str(vec_a), f"a={vec_a}")
// property z clampom: HP hochu 999 i -5, validator kazhe "n"
class PlayerBad {
    var _hp = 50
    def get hp() { return self._hp; }
    def set hp(v) {
        if v < 0 { v = 0; }
        if v > 100 { v = 100; }
        self._hp = v;
    }
    def get alive() { return self._hp > 0; }
}
var pl_bad = PlayerBad()
print(pl_bad.hp, pl_bad.alive)
pl_bad.hp = 999
print(pl_bad.hp)
pl_bad.hp = -5
print(pl_bad.hp, pl_bad.alive)
// callable container
class BagBad {
    var items = []
    def init() { self.items = ["sword", "potion"]; }
    def length() { return len(self.items); }
    def get(i) { return self.items[i]; }
    def set(i, v) { self.items[i] = v; return v; }
    def contains(x) { return x in self.items; }
    def call() { return "bag!"; }
}
var bag_bad = BagBad()
print(len(bag_bad), bag_bad[1])
bag_bad[0] = "shield"
print(bag_bad[0], "shield" in bag_bad, "bow" in bag_bad)
print(bag_bad()) // ekzempiar yak funkcia, norme?
// iterator protocols
class NextBad {
    var n = 0
    def next() {
        self.n += 1
        if self.n > 3 { return nil; }
        return self.n * 10;
    }
}
for v_next in NextBad() { print(v_next); }
class LimitedBad {
    var n = 100
    var lim = 0
    def init(lim) { self.lim = lim; }
    def next() {
        self.n += 1
        if self.n > 100 + self.lim { return nil; }
        return self.n;
    }
}
class RangeBad {
    var cur = 0
    def iter() { return LimitedBad(2); }
}
for v_range in RangeBad() { print(v_range); }
// struct rivny za znachenniam, class - za identity. chomu tak? tak
struct PointBad { int x = 0; int y = 0; }
var pt1 = PointBad()
pt1.x = 5
var pt2 = PointBad()
pt2.x = 5
print(pt1 == pt2, pt1 == pt1)
class RefBad { var x = 1; }
var ref1 = RefBad()
print(ref1 == ref1, ref1 == RefBad())
// inheritance + super
class BaseBad {
    var name = "";
    def init(name) { self.name = name; }
    def describe() { return "Base(" + self.name + ")"; }
}
class ChildBad extends BaseBad {
    var hp_child = 100;
    def describe() { return super.describe() + " HP=" + str(self.hp_child); }
}
var child_bad_instance = ChildBad("hero");
print(child_bad_instance.describe());
class GrandChildBad extends ChildBad {
    var extra_field = 0;
    def init(name, extra) {
        super.init(name);
        self.extra_field = extra;
    }
}
var grand_bad = GrandChildBad("boss", 777);
print(grand_bad.name, grand_bad.extra_field, grand_bad.describe());
// static
class VecStaticBad {
    static def zero() { return 0; }
    static def add(a, b) { return a + b; }
    def length() { return 42; }
}
print(VecStaticBad.zero());
print(VecStaticBad.add(2, 3));
var vs_bad = VecStaticBad();
print(vs_bad.zero()); // static cherez instans, boiagusia
print(vs_bad.length());
class ChildStaticBad extends VecStaticBad {
    def call_parent() { return super.zero(); }
}
print(ChildStaticBad().call_parent());
print(ChildStaticBad.add(10, 5));
// optional chaining ?. i ??
class WeaponBad {
    var damage = 5;
}
class OptPlayerBad {
    var weapon = nil;
    def greet() { return "hi"; }
}
var opt_bad = OptPlayerBad();
print(opt_bad.weapon?.damage);
print(opt_bad.weapon?.damage ?? 0);
print(opt_bad?.greet());
opt_bad.weapon = WeaponBad();
print(opt_bad.weapon?.damage);
var user_opt = {"profile": {"name": "hero"}};
print(user_opt?.profile?.name);
var empty_opt = nil;
print(empty_opt?.profile?.name);
print(empty_opt?.missing.deep.value);
def boom_bad() {
    print("BOOM SHOULD NOT PRINT");
    return 1;
}
print(empty_opt?.method(boom_bad())); // boom ne vyklychetsia, chain korotkyi
print("after optional, boom survived");
// class extends struct i super.toString()
class NamedVecBad extends VecBad {
    var name_vec = "v"
    def toString() { return self.name_vec + "=" + str(super.toString()); }
}
var named_vec_bad = NamedVecBad(1, 1)
print(named_vec_bad)
print(named_vec_bad + VecBad(2, 2))

// ============ 11. TRY / THROW / FINALLY / RESULT / ASSERT ============
try {
    print("try before boom");
    print(1 / 0);
} catch err_bad {
    print("caught:", err_bad);
} finally {
    print("finally always, na kozhen vypadok");
}
try {
    throw "boom";
} catch {
    print("caught no var");
} finally {
    print("cleanup lol");
}
def early_bad() {
    try {
        return 5;
    } finally {
        print("fin-return");
    }
}
print(early_bad());
for i_fin in range(3) {
    try {
        if i_fin == 1 { continue; }
        print(i_fin);
    } finally {
        print("fin-loop");
    }
}
try {
    regex("("); // broken regex yak error, ne crash
} catch err_re {
    print("regex broken as expected:", err_re);
}
def divide_bad(a, b) {
    if b == 0 {
        return resultError("the division by zero");
    }
    return resultOk(a / b);
}
var result_bad = divide_bad(10, 2);
print(isOk(result_bad), isError(result_bad), unwrap(result_bad));
var result_err_bad = divide_bad(1, 0);
print(isOk(result_err_bad), isError(result_err_bad));
print(result_err_bad["error"]);
print(unwrapOr(result_err_bad, 0.0));
assert(1 < 2, "math still works")
assertEqual(2 + 2, 4, "2+2=4 kapets")

// ============ 12. MATH / REGEX / JSON / SPL - z zvaly ska ============
seed(42) // deterministic random, naiposynerhii
print(random.range(1, 100), random.range(1, 100))
print(sqrt(16.0), floor(3.7), ceil(3.2), round(3.5));
print(pow(2.0, 10.0));
print(gcd(12, 18), factorial(5), is_prime(7), is_prime(8))
print(sum([1, 2, 3]), mean([1, 2, 3]), abs(-5), sign(-3))
print(clamp(5, 0, 10), lerp(0, 10, 0.5))
print(min(3, 1, 2), max([3, 1, 2]))
var mail_bad = regex("(\\w+)@(\\w+)\\.(\\w+)");
print(regexTest(mail_bad, "write to user@spectra3d.org"));
print(regexReplace(mail_bad, "user@spectra3d.org", "$1 at $3"));
print(regexSplit(regex("\\s*,\\s*"), "a, b ,c"));
var data_bad = {"name": "Spectra3D", "version": 3, "tags": ["engine", "script"]};
var json_text_bad = json_stringify(data_bad);
print(json_text_bad);
var parsed_bad = json_parse(json_text_bad);
print(parsed_bad["name"], parsed_bad["tags"][1]);
print(json_pretty({"a": 1}))
var level_text_bad = """
{
    name = "level_01"
    version = 3
    player = { hp = 100, name = 'hero' }
}
"""
var spl_data_bad = spl_parse(level_text_bad)
print(spl_data_bad["name"], spl_data_bad["player"]["hp"], spl_data_bad["player"]["name"])
print(spl_stringify(spl_data_bad))
print(spl_pretty({"a": 1, "b": [1, 2]}))
var spl_one_line = spl_parse("{a = 1, b = 'hi'}")
print(spl_one_line["a"], spl_one_line["b"])
print(args) // argumenty pislja --
print(getenv("SPS_NOPE_XYZ")) // nil, bo heo heo heo

// ============ 13. FINALE: main() avtomatychno startue v kinci programy ============
def main() {
    print("== main() finale, zapustyvsia sam ==".colour(255, 255, 0))
    print("fib from main:", fib_bad(10))
    print(one_liner_greet("finale"))
    print(greet_default(name = "SPS", punct = "!!!"))
    print("global counter = " + str(global_huita_counter))
    print("vse, huita svershilas".color("#00FFFF"))
}
print("=== HUITA END. jakscyo ty tse bachysh - vono zapustylos".colour(255, 0, 255))
// main() tut bil'she ne vyklykaiemo rukamy - vin zapustytsia sam pislia tsogo printa
