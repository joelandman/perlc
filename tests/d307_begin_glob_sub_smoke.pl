# D307: a sub installed by a glob assignment in BEGIN is a known sub for
# the rest of the file (Pod::Simple's DEBUG constant).
use strict; use warnings;
BEGIN { no strict 'refs'; *DEBUG = sub () {0} unless defined &DEBUG }
print "debug\n" if DEBUG > 2;
print DEBUG, "\n";
print DEBUG + 1, "\n";
DEBUG and print "never\n";
print "done\n";
