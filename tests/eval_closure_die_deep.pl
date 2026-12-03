# D299: eval-only closure names are detached/cleared when a die unwinds
# the declaring scope, through sub frames, nested blocks and loops.
no warnings 'closure';
sub show { my $v = shift; defined $v ? $v : "undef" }

# die out of a sub: the scope is the sub body
our @keep;
sub make_and_die {
    my $z = shift;
    my $f = sub { eval '$z' };
    my $g = sub { $z };
    @keep = ($f, $g);
    die "out of make_and_die\n";
}
eval { make_and_die(9) };
print "1: $@";
print "1: eval=", show($keep[0]->()), " cap=", $keep[1]->(), "\n";

# die several frames deeper than the declaring scope
sub inner { die "deep\n" }
sub middle { inner() }
sub outer_frame {
    my $w = "w";
    push @keep, sub { eval '$w' }, sub { $w };
    middle();
}
@keep = ();
eval { outer_frame() };
print "2: $@";
print "2: eval=", show($keep[0]->()), " cap=", $keep[1]->(), "\n";

# closure created in an inner block, die after that block closed
my ($e3, $c3);
eval {
    my $v = 33;
    { $e3 = sub { eval '$v' }; $c3 = sub { $v }; }
    die "after inner\n";
};
print "3: $@";
print "3: eval=", show($e3->()), " cap=", $c3->(), "\n";

# a loop: the die comes on an iteration before that iteration's closure
my @evs;
for my $i (1 .. 4) {
    eval {
        my $n = "n$i";
        die "early $i\n" if $i == 3;
        push @evs, [ sub { eval '$n' }, sub { $n } ];
        die "late $i\n" if $i % 2 == 0;
    };
    print "4: i=$i err=", ($@ eq '' ? "none\n" : $@);
}
print "4: ", join(" ", map { show($_->[0]->()) . "/" . $_->[1]->() } @evs), "\n";

# eval-only (no capturing closure): cleared on die, also in a loop
my @only;
for my $i (1 .. 3) {
    eval {
        my $s = "s$i";
        push @only, sub { eval '$s' };
        die "x\n" if $i != 2;
    };
}
print "5: ", join(" ", map { show($_->()) } @only), "\n";

# the eval closure called while the scope is still live sees the value
my $live;
eval {
    my $q = "live";
    my $f = sub { eval '$q' };
    my $g = sub { $q };
    $live = $f->();
    $q = "changed";
    $live .= "," . $f->() . "," . $g->();
    die "done\n";
};
print "6: $live\n";

# objects: the detached value is released (DESTROY runs) when only the
# eval closure would have held it
package Obj; sub new { bless { n => $_[1] }, $_[0] } sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;
my $ef;
eval {
    my $o = Obj->new("a");
    $ef = sub { eval '$o' };
    die "obj\n";
};
print "7: after die, ref=", (ref($ef->()) || "none"), "\n";
my ($ef2, $cf2);
eval {
    my $o = Obj->new("b");
    $ef2 = sub { eval '$o' };
    $cf2 = sub { $o };
    die "obj2\n";
};
print "8: eval=", (ref($ef2->()) || "none"), " cap=", ref($cf2->()), "\n";
undef $cf2;
print "9: end\n";
