# D333: "${...}" in an interpolated string is a simple variable name (the
# braces are disambiguation, NOT a deref) OR a full expression ("${$r}",
# "${$_[0]}", "${ $r }") that gets evaluated and derefed as a SCALAR ref.
# The old scanner took everything up to the first '}' as a variable NAME,
# so "${$_[0]}" became a scalar literally named "$_[0]" (undef) — that
# made Mojo::File::to_string ("${$_[0]}") return "" and broke Prefork's
# pid_file. NOTE: the ${EXPR} form DEREFs, so EXPR must evaluate to a
# scalar ref; a plain string inside the braces dies (and "${ $h{k} }" is
# not even valid perl).
use strict; use warnings;

my $name = "world";
my $r    = \"hello";
my $sv   = \"nested";

print "1 simple=[${name}]\n";
print "2 deref=[${$r}]\n";
print "3 spaced=[${ $r }]\n";
print "4 spaced-deref=[${ $sv }]\n";
print "5 arg0=[", to_string(\"from-arg"), "]\n";

# the Mojo::File::to_string shape exactly: a sub whose body is "${$_[0]}".
# $_[0] is a SCALAR ref (a Mojo::File is a blessed scalar ref), so the
# braces deref it to the underlying string.
sub to_string { return "${$_[0]}" }

# a qualified name in braces is still the variable, no deref
$main::pkg_var = "pkgval";
print "6 qualified=[${main::pkg_var}]\n";