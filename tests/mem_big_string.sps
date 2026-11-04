// Жорсткий тест пам'яті: великі рядки і багато конкатенацій
var s = "";
var i = 0;
while (i < 20000) {
    s = s + "A";
    i = i + 1;
}
print(len(s));
print(s[0]);
print(s[len(s) - 1]);
