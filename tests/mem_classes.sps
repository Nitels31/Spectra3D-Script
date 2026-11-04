// Жорсткий тест пам'яті: багато класів і об'єктів
class Point {
    float x;
    float y;

    def init(x, y) {
        self.x = x;
        self.y = y;
    }
    def dist() {
        return self.x * self.x + self.y * self.y;
    }
}

var total = 0;
var i = 0;
while (i < 2000) {
    var p = Point(i, i * 2);
    total = total + p.dist();
    i = i + 1;
}
print(total);
