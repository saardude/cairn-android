/* Python as a program on Android: python.org ships only the library. */
#include <Python.h>
int main(int argc, char **argv) { return Py_BytesMain(argc, argv); }
