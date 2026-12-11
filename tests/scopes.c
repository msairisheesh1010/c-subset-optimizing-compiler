// Block scoping and shadowing.
int main() {
  int x = 1;
  {
    int x = 2;
    print(x);
    {
      int x = 3;
      x += 10;
      print(x);
    }
    print(x);
  }
  print(x);
  for (int x = 7; x < 9; x++) print(x);
  print(x);
  int y;  // uninitialised locals start at 0 in MiniC
  print(y);
  return 0;
}
