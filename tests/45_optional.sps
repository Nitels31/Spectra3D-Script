// optional chaining: a nil link makes the whole chain nil
class Weapon {
    var damage = 5;
}
class Player {
    var weapon = nil;
    def greet() { return "hi"; }
}

var p = Player();
print(p.weapon?.damage);
print(p.weapon?.damage ?? 0);
print(p?.greet());

p.weapon = Weapon();
print(p.weapon?.damage);

var user = {"profile": {"name": "hero"}};
print(user?.profile?.name);

var empty = nil;
print(empty?.profile?.name);
print(empty?.missing.deep.value);

def boom() {
    print("BOOM");
    return 1;
}
print(empty?.method(boom()));
print("after");
