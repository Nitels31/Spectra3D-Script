// static methods are called on the class (no self), and via an instance
class Vec {
    static def zero() { return 0; }
    static def add(a, b) { return a + b; }
    def length() { return 42; }
}

print(Vec.zero());
print(Vec.add(2, 3));

var v = Vec();
print(v.zero());
print(v.length());

class Child extends Vec {
    def call_parent() { return super.zero(); }
}
print(Child().call_parent());
print(Child.add(10, 5));
