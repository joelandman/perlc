# D347 deep: the wantarray context stack stays coherent well past the old
# 64-entry cap.  Beyond the smoke test's scalar-frame saturation, this
# exercises: a pure list-context recursion deeper than the cap, a 3-element
# list return at depth, wantarray() reporting the right context at depth
# (list AND scalar), void-context calls at depth, and repeated saturation
# cycles (the stack must not drift between requests).
use strict;
use warnings;
no warnings 'recursion';

# 1. pure list-context recursion deeper than the old cap: every frame is
#    list context, so the full 2-element list must survive to the top.
sub listrec {
    my ($n) = @_;
    return (7, 8) if $n <= 0;
    return listrec($n - 1);
}
my @a = listrec(150);
print "1 listrec count=", scalar(@a), " vals=", join(",", @a), "\n";

# 2. a 3-element list return at depth (scalar frames underneath).
sub three { return ("x", "y", "z"); }
sub deep3 {
    my ($n) = @_;
    if ($n <= 0) {
        my @r = three();
        return scalar(@r);
    }
    my $v = deep3($n - 1);
    return $v;
}
print "2 deep3 count=", deep3(90), "\n";

# 3. wantarray() must report the true context at depth.
sub ctxprobe {
    return "list" if wantarray();
    return "scalar";
}
sub deepctx {
    my ($n) = @_;
    if ($n <= 0) {
        my @l = ctxprobe();       # list context
        my $s = ctxprobe();       # scalar context
        return "$l[0]/$s";
    }
    my $v = deepctx($n - 1);
    return $v;
}
print "3 deepctx=", deepctx(80), "\n";

# 4. void-context calls at depth must not corrupt the stack either.
sub voidsub { my @x = @_; return; }
sub deepvoid {
    my ($n) = @_;
    if ($n <= 0) {
        voidsub(1, 2, 3);         # void context
        my @r = ("p", "q");       # list still intact afterwards
        return scalar(@r);
    }
    my $v = deepvoid($n - 1);
    return $v;
}
print "4 deepvoid count=", deepvoid(80), "\n";

# 5. repeated saturation: two independent deep list calls in a row must
#    both be correct (no drift from the first).
my @b = do { my @r = listrec(120); @r };
my @c = do { my @r = listrec(120); @r };
print "5 repeat b=", scalar(@b), " c=", scalar(@c),
      " vals=", join(",", @b), "|", join(",", @c), "\n";