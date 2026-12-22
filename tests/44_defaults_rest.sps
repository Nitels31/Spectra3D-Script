// default parameter values and a variadic "...rest" parameter
def greet(name = "world", punct = "!") {
    return "hello " + name + punct;
}
print(greet());
print(greet("SPS"));
print(greet("SPS", "?"));

def f(a, b = 10, c = -2.5, d = true, e = nil) {
    print(a, b, c, d, e);
}
f(1);
f(1, 2, 3, false, "x");

def sum_all(first, ...rest) {
    var total = first;
    for x in rest { total += x; }
    return total;
}
print(sum_all(1));
print(sum_all(1, 2, 3, 4));

def count(...args) {
    return len(args);
}
print(count());
print(count(1, 2));

class Player {
    var name = "";
    var hp = 100;
    def init(name = "anon") { self.name = name; }
    def heal(amount = 10) {
        self.hp += amount;
        return self.hp;
    }
    static def make(name = "x") { return name; }
}

var p = Player();
print(p.name);
print(p.heal());
print(p.heal(5));
print(Player.make());
