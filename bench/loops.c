// Nested loops with loop-invariant and common subexpressions.
int kernel(int a, int b, int n) {
  int sum = 0;
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < n; j++) {
      int x = (a * b + 7) * i;
      int y = (a * b + 7) * j;
      sum += (x ^ y) + (a * b + 7);
    }
  }
  return sum;
}
int main() { print(kernel(3, 5, 3000)); return 0; }
