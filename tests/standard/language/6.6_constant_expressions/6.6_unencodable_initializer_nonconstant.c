/* #256 control: an initializer that is not a constant expression is still an
 * error (6.7.9p4), not the zero-initialization warning. */

int y = 3;
int g = y;
