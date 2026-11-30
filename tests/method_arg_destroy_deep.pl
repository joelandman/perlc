# DESTROY timing after method calls, callbacks, and objects passed as args.
package Node;
my $live = 0;
sub new { my ($c, %a) = @_; $live++; return bless { %a }, $c }
sub id { $_[0]{id} }
sub self { my $s = shift; return $s }
sub first_arg { return $_[1] }
sub args_back { my $s = shift; return @_ }
sub adopt { my ($s, $kid) = @_; $s->{kid} = $kid; return $s }
sub kid { $_[0]{kid} }
sub ctx { return wantarray ? "list" : "scalar" }
sub DESTROY { my $s = shift; $live--; print "DESTROY $s->{id} live=$live\n" }

package Leaf;
our @ISA = ('Node');
sub id { my $s = shift; return "leaf:" . $s->SUPER::id() }

package Auto;
our $AUTOLOAD;
sub new { bless { id => $_[1] }, $_[0] }
sub AUTOLOAD { my $s = shift; my $m = $AUTOLOAD; $m =~ s/.*:://; return if $m eq 'DESTROY'; return "auto($m,$s->{id})" }

package main;

{
    my $a = Node->new(id => "a");
    print "id=", $a->id, " self=", $a->self->id, "\n";
}
print "-- scope a closed\n";

my $b = Node->new(id => "b");
my $c = Node->new(id => "c");
my $back = $b->first_arg($c);
print "first_arg=", $back->id, "\n";
undef $c;
print "-- c still held by back\n";
undef $back;
print "-- back released\n";

my @l = $b->args_back(1, 2, 3);
print "args_back=@l ctx=", scalar($b->ctx), "/", ($b->ctx)[0], "\n";

my $kid = Node->new(id => "kid");
$b->adopt($kid)->adopt($kid);
undef $kid;
print "-- kid held by b\n";
print "kid=", $b->kid->id, "\n";
undef $b;
print "-- b released (kid follows)\n";

my $leaf = Leaf->new(id => "x");
print "leaf=", $leaf->id, "\n";
my $m = "id";
print "dyn=", $leaf->$m, "\n";
undef $leaf;
print "-- leaf released\n";

my $au = Auto->new("q");
print $au->frob, "\n";

my $cb = sub { my ($n) = @_; return $n->id . "!" };
my $tmp = Node->new(id => "cbarg");
print "cb=", $cb->($tmp), "\n";
undef $tmp;
print "-- cbarg released\n";
print "cb2=", $cb->(Node->new(id => "temp")), "\n";
print "-- temps released\n";

my @objs = map { Node->new(id => "m$_") } 1 .. 3;
print "ids=", join(",", map { $_->id } @objs), "\n";
@objs = ();
print "live=$live\n";
print "deep_done\n";
