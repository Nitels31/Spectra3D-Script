def foo(a) {
    return a * 2
}
def bar() {
    def foo(a) {
        return a + 100
    }
    return foo(5)
}
print(bar())
