// Жорсткий тест пам'яті: formatting великих рядків
var s = "";
var i = 0;
while (i < 10000) {
    s = s + "x";
    i = i + 1;
}
var r = "{} {} {}".format(s, len(s), 42);
print(len(r));
print(r[0]);
