// Stack exhaustion: deep recursion must produce a "stack overflow" runtime
// error instead of a segfault / silent buffer overflow.
def recurse(n) {
    if n <= 0 { return 0 }
    return 1 + recurse(n - 1)
}
print(recurse(1000000))
