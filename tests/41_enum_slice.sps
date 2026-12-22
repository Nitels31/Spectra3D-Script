// enum constants, slices and the nil-coalescing operator
enum State {
    Idle,
    Run,
    Jump = 10,
    Fall
}
print(State.Idle, State.Run, State.Jump, State.Fall);

var text = "hello world";
print(text[0:5]);
print(text[6:]);
print(text[::-1]);

var list = [0, 1, 2, 3, 4, 5];
print(list[1:4]);
print(list[4:1:-1]);
print(list[10:20]);

var missing = nil;
print(missing ?? "default");
var present = 7;
print(present ?? 0);
print(missing ?? missing ?? 3);
