// More simultaneously live values than registers, kept alive across calls,
// so the allocator must spill some of them.
int id(int x) { return x; }
int main() {
  int s = 0;
  for (int i = 1; i <= 3; i++) {
    int a = i * 1, b = i * 2, c = i * 3, d = i * 4, e = i * 5, f = i * 6, g = i * 7;
    int h = i * 8, j = i * 9, k = i * 10, l = i * 11, m = i * 12, n = i * 13, o = i * 14;
    int t = id(a + b);
    s += t + a + b + c + d + e + f + g + h + j + k + l + m + n + o;
    s += a * o - b * n + c * m - d * l + e * k - f * j + g * h;
  }
  print(s);
  return 0;
}
