# D323 deep: the full bareword-call surface — nested bareword calls, list /
# hash / statement contexts, a native import as a qualified call argument,
# and the shapes that must NOT change (a trailing bareword that is not a
# declared sub stays the D36 string style under no strict 'subs').
use strict; use warnings;
use Digest::MD5 qw(md5_hex);

sub wrap   { return "wrap(" . $_[0] . ")" }
sub tag    { return "TAG" }
sub double { return "D(" . $_[0] . ")" }
sub take   { my @a = @_; return "take(" . join(",", @a) . ")" }

# nested bareword calls
my $z = wrap double(tag());
print "1 nested=[$z]\n";

# statement-level assignment (the silent-misparse shape)
my $y;
$y = wrap tag();
print "2 stmt=[$y]\n";

# list and hash contexts
my @list = (wrap tag(), wrap md5_hex("abc"));
print "3 list=[", join("|", @list), "]\n";
my %h = (k => wrap tag());
print "4 hash=[", join("|", sort map { "$_=$h{$_}" } keys %h), "]\n";

# as an argument to another sub
print "5 arg=[", take(wrap tag()), "]\n";

# native import, qualified form
print "6 qual=[", wrap(Digest::MD5::md5_hex("abc")), "]\n";

# the trailing bareword is a zero-arg call even with a following operator
my $op = wrap(tag()) . "-x";
print "7 op=[$op]\n";

# forward reference (declared later in the file): declaredSubs_ is fully
# populated by the pre-pass, so this parses too
my $fwd = wrap later_tag();
sub later_tag { return "LATER" }
print "8 fwd=[$fwd]\n";

# D36 string style must survive: under no strict 'subs', a trailing
# bareword that is NOT a declared sub auto-quotes
{
    no strict 'subs';
    my $s = wrap not_a_sub_here;
    print "9 string-style=[$s]\n";
}