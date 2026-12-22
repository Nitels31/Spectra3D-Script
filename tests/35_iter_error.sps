// iterating a non-iterable value is a catchable error, not a crash
class Counter {
    var i = 0;
}

try {
    for x in Counter() {
        print(x);
    }
} catch e {
    print("caught:", e);
}
print("done");
