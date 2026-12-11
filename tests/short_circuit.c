// && and || must not evaluate their right side when the left decides.
int noisy(int v) {
  print(100 + v);
  return v;
}
int main() {
  if (noisy(0) && noisy(1)) print(1);   // prints 100 only
  if (noisy(1) || noisy(2)) print(2);   // prints 101, then 2
  int x = noisy(3) && noisy(0);         // prints 103, 100
  print(x);
  print(0 || 7);
  print(5 && 0);
  print(!5);
  print(!0);
  return 0;
}
