// super calls the parent implementation with the same self
class Entity {
    var name = "";
    def init(name) { self.name = name; }
    def describe() { return "Entity(" + self.name + ")"; }
}

class Player extends Entity {
    var hp = 100;
    def describe() { return super.describe() + " HP=" + str(self.hp); }
    def get() { return super.name; }
}

var p = Player("hero");
print(p.describe());
print(p.get());

class Base {
    var x = 0;
    def init(x) { self.x = x; }
}

class Child extends Base {
    var y = 0;
    def init(x, y) {
        super.init(x);
        self.y = y;
    }
}

var c = Child(3, 4);
print(c.x, c.y);
