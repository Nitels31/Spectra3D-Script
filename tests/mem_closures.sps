// Жорсткий тест пам'яті: багато замикань (closures)
def make_counter(start) {
    var count = start;
    def increment() {
        count = count + 1;
        return count;
    }
    return increment;
}

var total = 0;
var counters = [];
var i = 0;
while (i < 500) {
    counters = counters + [make_counter(i)];
    i = i + 1;
}
i = 0;
while (i < 500) {
    total = total + counters[i]();
    i = i + 1;
}
print(total);
