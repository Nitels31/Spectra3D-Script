// finally runs on every path out of a try block; throw raises a catchable error
try {
    print("a");
} finally {
    print("fin-normal");
}

try {
    print(1 / 0);
} catch e {
    print("caught");
} finally {
    print("fin-catch");
}

try {
    try {
        throw "boom";
    } finally {
        print("fin-rethrow");
    }
} catch {
    print("caught-novar");
}

def early() {
    try {
        return 5;
    } finally {
        print("fin-return");
    }
}
print(early());

for i in range(4) {
    try {
        if i == 1 { continue; }
        if i == 3 { break; }
        print(i);
    } finally {
        print("fin-loop");
    }
}
print("done");
