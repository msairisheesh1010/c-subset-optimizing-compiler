// The product (scale * 3 + 1) does not change inside the loops and is hoisted.
int work(int scale, int n) {
  int sum = 0;
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) sum += (scale * 3 + 1) * i + j;
  return sum;
}
int main() {
  print(work(7, 300));
  print(work(-2, 10));
  return 0;
}
