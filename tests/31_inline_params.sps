struct Point { int x = 0; int y = 0; }
def consumer(s) { s.x = 999; return 0 }
def apply(print, s) { print(s); return 0 }
def caller() {
    let p = Point()
    p.x = 1
    p.y = 2
    apply(consumer, p)
    return p.x
}
print(caller())
