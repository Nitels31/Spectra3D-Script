struct Vec2 {
    float x = 0
    float y = 0
    def init(x, y) { self.x = x; self.y = y; }
    def operator+(o) { return Vec2(self.x + o.x, self.y + o.y); }
    def operator-(o) { return Vec2(self.x - o.x, self.y - o.y); }
    def operator*(k) { return Vec2(self.x * k, self.y * k); }
    def operator==(o) { return self.x == o.x and self.y == o.y; }
    def operator<(o) { return (self.x * self.x + self.y * self.y) < (o.x * o.x + o.y * o.y); }
    def toString() { return f"({self.x}, {self.y})"; }
}
var a = Vec2(1, 2)
var b = Vec2(3, 4)
print(a + b)
print(a * 10)
print(a - b)
print(a == Vec2(1, 2), a != b, a < b)
print(a)
print(str(a))
print(f"a={a}")
a += Vec2(100, 200)
print(a)
// properties
class Player {
    var _hp = 50
    def get hp() { return self._hp; }
    def set hp(v) {
        if v < 0 { v = 0; }
        if v > 100 { v = 100; }
        self._hp = v;
    }
    def get alive() { return self._hp > 0; }
}
var p = Player()
print(p.hp, p.alive)
p.hp = 999
print(p.hp)
p.hp = -5
print(p.hp, p.alive)
// custom container: length/get/set/call/iter/next/contains
class Bag {
    var items = []
    def init() { self.items = ["sword", "potion"]; }
    def length() { return len(self.items); }
    def get(i) { return self.items[i]; }
    def set(i, v) { self.items[i] = v; return v; }
    def contains(x) { return x in self.items; }
    def call() { return "bag!"; }
}
var bag = Bag()
print(len(bag), bag[1])
bag[0] = "shield"
print(bag[0], "shield" in bag, "bow" in bag)
print(bag())
class Counter {
    var n = 0
    def next() {
        self.n += 1
        if self.n > 3 { return nil; }
        return self.n * 10;
    }
}
for v in Counter() { print(v); }
class Counter2 {
    var n = 100
    var lim = 0
    def init(lim) { self.lim = lim; }
    def next() {
        self.n += 1
        if self.n > 100 + self.lim { return nil; }
        return self.n;
    }
}
class Range2 {
    var cur = 0
    def iter() { return Counter2(2); }
}
for v in Range2() { print(v); }
// struct value equality without operator==
struct Point { int x = 0; int y = 0; }
var p1 = Point()
p1.x = 5
var p2 = Point()
p2.x = 5
print(p1 == p2)
var p3 = p1
print(p3 == p1, p1 == p1)
class Ref { var x = 1; }
var r1 = Ref()
print(r1 == r1, r1 == Ref())
// inheritance of operators and properties
class NamedVec extends Vec2 {
    var name = "v"
    def toString() { return self.name + "=" + str(super.toString()); }
}
var nv = NamedVec(1, 1)
print(nv)
print(nv + Vec2(2, 2))
