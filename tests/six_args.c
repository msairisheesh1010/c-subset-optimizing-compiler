// All six register arguments, passed in the right order.
int weigh(int a, int b, int c, int d, int e, int f) {
  return a * 100000 + b * 10000 + c * 1000 + d * 100 + e * 10 + f;
}
int rotate(int a, int b, int c, int d, int e, int f) { return weigh(f, a, b, c, d, e); }
int main() {
  print(weigh(1, 2, 3, 4, 5, 6));
  print(rotate(1, 2, 3, 4, 5, 6));
  print(rotate(rotate(1, 2, 3, 4, 5, 6), 0, 0, 0, 0, 1));
  return 0;
}
