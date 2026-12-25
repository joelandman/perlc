# D315 deep: `$`-anchor-vs-special-variable in regex interpolation. A `$`
# end-anchor that follows an interpolated variable (inside a group, or inside
# \Q..\E) must stay an anchor / literal — it must NOT be read as one of
# Perl's `$`-punctuation or format special variables (`$)`, `$(`, `$<`, `$>`,
# `$.`, `$,`, `$!`, `$/`, `$|`, `$?`, `$~`, `$%`, `$=`, `$-`, `$:`, `$^`),
# which are only special inside double-quoted STRINGS. Real vars ($name,
# @arr, $1, $&) still interpolate. Mirrors the Mojo::Path / Mojo::URL
# route patterns (`$arg(?:/|$)`, `\Q$arg\E(?:/|$)`) that motivated the fix.
use strict; use warnings;

my $arg = '/foo';
my $r   = '/foo';

# --- the motivating shapes: `$` anchor after an interpolated var ---
print "A1 = ", ($r =~ m!$arg(?:/|$)!   ? 1 : 0), "\n";   # end-alt in group
print "A2 = ", ($r =~ m!$arg(?:|$)!    ? 1 : 0), "\n";   # empty-alt in group
print "A3 = ", ($r =~ m!$arg(?:$)!     ? 1 : 0), "\n";   # anchor-only group
print "A4 = ", ($r =~ m!$arg$!         ? 1 : 0), "\n";   # anchor, no group
print "A5 = ", ($r =~ m!($arg)(?:/|$)! ? 1 : 0), "\n";   # capture then anchor grp
print "A6 = ", ($r =~ m!$arg(?:/|)$!   ? 1 : 0), "\n";   # anchor outside group
print "A7 = ", ($r =~ m!$arg/!         ? 1 : 0), "\n";   # control: no match
print "A8 = ", ($r =~ m!$arg!          ? 1 : 0), "\n";   # control: match

# --- `$` anchor immediately before a group close (balanced group), the
#     `$)` adjacency that used to be misread as the gid special variable ---
print "B1 = ", ('/foo' =~ m!^(?:/foo$)!  ? 1 : 0), "\n";
print "B2 = ", (''      =~ m!^(?:$|foo)! ? 1 : 0), "\n";

# --- `$` inside \Q..\E followed by an anchor (the Path case) ---
print "C1 = ", ('/foo/bar' =~ m!^\Q$arg\E(?:/|$)! ? 1 : 0), "\n";
print "C2 = ", ('/foo/bar' =~ m!^\Q$arg\E!        ? 1 : 0), "\n";
print "C3 = ", ('/baz/qux' =~ m!^\Q$arg\E!        ? 1 : 0), "\n";
my $meta = 'a.b';
print "C4 = ", ('a.b' =~ m!\Q$meta\E! ? 1 : 0), "\n";   # quoted metachar matches literally
print "C5 = ", ('axb' =~ m!\Q$meta\E! ? 1 : 0), "\n";   # `.` is not a wildcard here

# --- qr// built from a var inside \Q..\E ---
my $re = qr!\Q$arg\E!;
print "D1 = ", ('/foo/bar' =~ $re ? 1 : 0), "\n";
print "D2 = ", ('/baz/qux' =~ $re ? 1 : 0), "\n";

# --- real interpolation still works alongside anchors ---
my $name = 'world';
print "E1 = ", ('hello world' =~ m!^hello $name$! ? 1 : 0), "\n";
print "E2 = ", ('hello there' =~ m!^hello $name$! ? 1 : 0), "\n";
my @list = ('a','b');
print "E3 = ", ('a b' =~ m!^@list$! ? 1 : 0), "\n";

# --- string-mode regression: the special names stay special in "..." ---
# (bind to a my first so `$)` is unambiguous; defined-only, value is env-dep)
my $gid = $);
my $pid = $$;
print "F1 = ", (defined $gid) ? "y" : "n", "\n";
print "F2 = ", (defined $pid) ? "y" : "n", "\n";
print "F3 = ", ("cost \$5" eq 'cost $5' ? 1 : 0), "\n";  # \$ literal in a string
print "done\n";