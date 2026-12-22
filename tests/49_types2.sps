// set type
var tags = set(["enemy", "boss", "enemy"])
print(len(tags), tags.has("boss"), "enemy" in tags, "npc" in tags)
print(tags.add("npc"), tags.add("npc"), len(tags))
print(tags.remove("boss"), tags.remove("boss"))
print(sorted(tags.toList()))
var a = set([1, 2, 3])
var b = set([2, 3, 4])
print(sorted((a | b).toList()), sorted((a & b).toList()), sorted((a - b).toList()))
print(sorted(a.union(b).toList()))
print(a == set([3, 2, 1]), a != b)
for t in tags { print(t); }
set typed
typed = set([9])
print(type(typed), typed)
var empty_set = set()
print(len(empty_set), empty_set)
// dict keys: numbers unify, objects by identity
var scores = {1: "one"}
print(scores[1.0])
class Ent { var id = 0; }
var e1 = Ent()
e1.id = 7
var by_ent = {e1: "hero"}
print(by_ent[e1])
print(groupBy([e1], def(e) { return e; })[e1][0].id)
// bytes
var data = readBytes("tests/01_hello.sps")
print(type(data), len(data) > 0)
var msg = bytes("hi")
print(msg, len(msg), msg[0], msg[1])
msg[0] = 72
print(msg.toString())
print(bytes([65, 66]), bytes(3))
var cat = bytes("AB") + bytes("CD")
print(cat.toString(), cat == bytes("ABCD"))
print(0 in cat, 65 in cat)
print(cat[1:3].toString(), cat[::-1].toString())
for byte in bytes("xy") { print(byte); }
print(writeBytes("out/_d.bin", bytes([0, 1, 2, 255])))
var back = readBytes("out/_d.bin")
print(len(back), back[3], back == bytes([0, 1, 2, 255]))
print(delete_file("out/_d.bin"))
print(hexEncode(bytes([255, 16])), hexDecode("ff10") == bytes([255, 16]))
print(base64Encode(bytes("hi")), base64Decode("aGk=") == bytes("hi"))
bytes typed_bytes
typed_bytes = bytes("z")
print(typed_bytes.toString())
// enum with payload + pattern matching
enum MobState { Idle, Chase(speed), Attack(target), Dead }
var s1 = MobState.Idle
var s2 = MobState.Chase(2.5)
var s3 = MobState.Attack("player")
print(s2[0], s2[1], s3[1])
switch s1 {
    case MobState.Idle: { print("idle"); break; }
    case MobState.Chase(sp): { print("chase", sp); break; }
    default: { print("other"); }
}
switch s2 {
    case MobState.Idle: { print("idle"); break; }
    case MobState.Chase(sp): { print("chase", sp); break; }
    default: { print("other"); }
}
switch s3 {
    case MobState.Attack(who): { print("attack", who); break; }
    default: { print("other"); }
}
switch MobState.Chase(9) {
    case MobState.Chase(9): { print("fast chase"); break; }
    case MobState.Chase(sp): { print("chase", sp); break; }
    default: { print("other"); }
}
print(MobState.Dead)
