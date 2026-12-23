#!/usr/bin/perl
# Feature 2 (custom-import validation bypass): a module with a *custom*
# import() that consumes pragma flags (-base/-strict) and a base-class
# name. None of those are @EXPORT names, so the pre-fix perlc threw
#   Error: "-base" is not exported by the ImportFlag module
# and failed to compile. The fix bypasses @EXPORT validation for any
# module that defines its own `sub import()`, so this compiles and runs
# byte-identically to real perl.
use strict;
use warnings;
use lib "tests/lib";

use ImportFlag '-base', '-strict', 'MyBaseClass';

print ImportFlag::greet(), "\n";
