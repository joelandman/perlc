#!/usr/bin/perl
# Feature 2 (deep): breadth across import forms and module styles.
#
#   * ImportAll defines its own `sub import()` (a custom import) while
#     also declaring @EXPORT / @EXPORT_OK. Every `use ImportAll ...`
#     below requests names that are NOT @EXPORT names (pragma flags and a
#     base-class name); the pre-fix perlc rejected each with "is not
#     exported". The bypass accepts them. Multiple forms are exercised:
#       - `use ImportAll;`          no-list  -> default @EXPORT path
#       - `use ImportAll '-base';`  one flag
#       - `use ImportAll '-strict','-signatures';`  several flags
#       - `use ImportAll 'MyBaseClass';`  a base-class name argument
#     (all uses after the first hit the already-loaded re-import branch.)
#   * PlainMod is a PLAIN @EXPORT_OK module (real Exporter). Its import
#     list must still be handled by the normal path (the bypass only
#     applies to modules with a custom import), so a valid import works.
#
# Everything is called qualified, so the observable output is identical to
# real perl regardless of whether @EXPORT names were auto-imported.
use strict;
use warnings;
use lib "tests/lib";

use ImportAll;
use ImportAll '-base';
use ImportAll '-strict', '-signatures';
use ImportAll 'MyBaseClass';
print "default=", ImportAll::defaultFunc(), "\n";
print "tagged=", ImportAll::tagged(), "\n";

use PlainMod qw(plainFunc);
print "plain=", PlainMod::plainFunc(), "\n";

print "deep_done\n";
