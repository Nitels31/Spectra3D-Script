// Struct copy: assigning a struct to a list index must copy the value, not
// store a reference. Mutating through the list must not affect the original.
struct Inner {
    int z = 0;
}
def test() {
    let a = Inner();
    a.z = 1;
    let list = [Inner()];
    list[0] = a;
    list[0].z = 99;
    return a.z;
}
print(test())
