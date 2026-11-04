// Жорсткий тест пам'яті: багато рядків і конкатенація
var arr = [];
var i = 0;
while (i < 10000) {
    arr = arr + ["str" + str(i)];
    i = i + 1;
}
var joined = "";
i = 0;
while (i < len(arr)) {
    joined = joined + arr[i];
    i = i + 1;
}
print(len(joined));
print(arr[0]);
print(arr[len(arr) - 1]);
