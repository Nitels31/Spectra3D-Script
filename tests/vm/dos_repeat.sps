// DoS protection: repeating a string an enormous number of times must be
// rejected quickly instead of allocating gigabytes or hanging.
try {
    let s = "a";
    let n = 1000000000000;
    print(len(s * n));
} catch e { print(e) }
