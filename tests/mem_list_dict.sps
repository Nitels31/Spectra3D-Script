// Жорсткий тест пам'яті: багато списків і словників
var total = 0;
var i = 0;
while (i < 1000) {
    var lst = [];
    var j = 0;
    while (j < 50) {
        lst = lst + [j];
        j = j + 1;
    }
    var d = {};
    j = 0;
    while (j < 50) {
        d["k" + str(j)] = j;
        j = j + 1;
    }
    total = total + len(lst);
    total = total + len(d);
    i = i + 1;
}
print(total);
