// unbounded recursion hits the call depth limit as a catchable error
def forever(n) {
    return forever(n + 1);
}

try {
    print(forever(0));
} catch e {
    print("caught:", e);
}
print("done");
