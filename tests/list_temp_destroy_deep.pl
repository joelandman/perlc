# DESTROY timing through list temporaries: map, push, list assignment,
# list returns, hash initialisation, and temporaries passed as arguments
# (they live until the end of the statement).
package N;
my $live = 0;
sub new { my ($c, $id) = @_; $live++; return bless { id => $id }, $c }
sub id { $_[0]{id} }
sub DESTROY { $live--; print "DESTROY $_[0]{id} live=$live\n" }
package main;

my @o = map { N->new("m$_") } 1 .. 3;
print "built ", scalar(@o), "\n";
@o = ();
print "-- map cleared\n";

my @p = (N->new("a"), N->new("b"));
undef @p;
print "-- list literal cleared\n";

push @p, N->new("q1"), N->new("q2");
splice(@p, 0, 1);
print "-- spliced\n";
@p = ();

sub mk  { return N->new("r") }
sub mk2 { return (N->new("s1"), N->new("s2")) }
my @r = mk();
my @s = mk2();
print "returns: ", join(",", map { $_->id } @r, @s), "\n";
@r = (); @s = ();
print "-- returns cleared\n";

my %h = (k => N->new("h1"));      # one key: hash order is random in perl
%h = ();
my %h2 = (j => N->new("h2"));
undef %h2;
print "-- hash cleared\n";

sub show { return "show(" . $_[0]->id . ")" }
print show(N->new("t1")), "\n";
print "-- after t1\n";
my $cb = sub { return "cb(" . $_[0]->id . ")" };
print $cb->(N->new("t2")), "\n";
print "-- after t2\n";
sub keep { return $_[0] }
my $k = keep(N->new("t3"));
print "kept ", $k->id, "\n";
undef $k;
print "-- after t3\n";
for my $i (1 .. 2) { my $id = N->new("L$i")->id; print "loop $id\n"; }
print "live=$live\n";
print "deep_done\n";
