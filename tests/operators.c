// Arithmetic, bitwise, shifts, comparisons, compound assignment and ++/--.
int main() {
  int a = 17, b = -5;
  print(a + b); print(a - b); print(a * b);
  print(a / b); print(a % b); print(-a / 4); print(-a % 4);  // C truncates toward zero
  print(a & 12); print(a | 12); print(a ^ 12); print(~a);
  print(a << 3); print(b >> 1); print(1 << 62);
  print(a < b); print(a <= 17); print(a > b); print(b >= 0); print(a == 17); print(a != 17);
  int c = 5;
  c += 3; print(c);
  c -= 1; print(c);
  c *= 4; print(c);
  c /= 3; print(c);
  c %= 5; print(c);
  c <<= 4; print(c);
  c >>= 2; print(c);
  c &= 6; print(c);
  c |= 9; print(c);
  c ^= 3; print(c);
  int d = c++; print(d); print(c);
  d = ++c; print(d); print(c);
  d = c--; print(d); print(c);
  print(-(-a)); print(+a);
  print(a > 10 ? a - 10 : 10 - a);
  return 0;
}
