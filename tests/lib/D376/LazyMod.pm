package D376::LazyMod;
# D376 test module: its top-level code prints a marker when (and only when)
# the module is loaded. A `require` nested in a sub body is lazy in real
# perl, so this must NOT print at program start — only when the require
# runs. (D376: perlc used to eagerly inline+hoist sub-nested requires,
# running this at program start.)
print "LazyMod TOPLEVEL\n";
sub marker { return "marker-ok"; }
1;