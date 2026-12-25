# D315: in a REGEX pattern, a `$` end-anchor that follows an interpolated
# variable (including inside a group, and inside \Q..\E) must stay an
# anchor / literal — it must NOT be read as one of Perl's `$`-punctuation
# or format special variables (`$)`, `$(`, `$<`, `$>`, `$.`, `$,`, `$!`,
# `$/`, `$|`, `$?`, `$~`, `$%`, `$=`, `$-`, `$:`, `$^`), which are only
# special inside double-quoted STRINGS. Real vars ($name, @arr, $1, $&)
# still interpolate.
use strict; use warnings;
my $arg = '/foo';
my $r   = '/foo';
print "anchor-in-group    = ", ($r =~ m!$arg(?:/|$)!   ? 1 : 0), "\n";
print "anchor-only-group  = ", ($r =~ m!$arg(?:$)!     ? 1 : 0), "\n";
print "anchor-no-group    = ", ($r =~ m!$arg$!         ? 1 : 0), "\n";
print "capture-then-anchor= ", ($r =~ m!($arg)(?:/|$)! ? 1 : 0), "\n";
print "anchor-outside-grp = ", ($r =~ m!$arg(?:/|)$!   ? 1 : 0), "\n";
print "qvar-then-anchor   = ", ('/foo/bar' =~ m!^\Q$arg\E(?:/|$)! ? 1 : 0), "\n";
print "plain-var-anchor   = ", ('/foo/bar' =~ m!^$arg(?:/|$)!    ? 1 : 0), "\n";
print "qvar-only          = ", ('/foo/bar' =~ m!^\Q$arg\E!       ? 1 : 0), "\n";