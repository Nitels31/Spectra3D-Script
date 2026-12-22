// regressions: main() runs automatically at the end, switch cases fall
// through like in C, .color()/.colour() stay plain when stdout is not a
// TTY (the test harness captures output), empty statements and trailing
// commas in list / dict / call literals are accepted
print("top1");;
def main() { print("in main"); return 1; }
print("top2");;

switch 1 {
    case 1: { print("one") }
    case 2: { print("two") }
    default: { print("def") }
}
switch 2 {
    case 1: { print("one") }
    case 2: { print("two"); break; }
    default: { print("def") }
}
switch 9 {
    case 1: { print("one") }
    default: { print("def") }
}

print("text".color("#FF0000"))
print("text".colour(255, 0, 0))
print(len("stored".color("#FF0000")))

;;;
print([1, 2, 3,])
print({"a": 1,})
print("call",)
