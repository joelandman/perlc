# exit() and an uncaught die unwind every frame first (D290): lexicals of
# the subs being left are freed (DESTROY runs), `local` values are restored,
# then the main lexicals are released, END blocks run, and global
# destruction comes last. The die message goes to STDERR; the harness
# compares STDOUT, so the order below is all on STDOUT.
use strict;
use warnings;
$| = 1;
package Obj;
sub new { my ($c, $n) = @_; bless { n => $n }, $c }
sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;
our $mode = "normal";
END { print "END mode=$mode\n" }
my $top = Obj->new("main-lexical");
sub inner {
    my $o = Obj->new("inner-frame");
    local $mode = "localized";
    print "inner sees mode=$mode\n";
    if ($ENV{GD_DIE}) { die "dying\n" }
    exit 3;
}
sub outer {
    my @frame = (Obj->new("outer-frame-0"), Obj->new("outer-frame-1"));
    my %h = (k => Obj->new("outer-hash"));
    for my $i (1 .. 2) {
        my $loop = Obj->new("loop-$i");
        inner() if $i == 2;
    }
}
outer();
print "not reached\n";
