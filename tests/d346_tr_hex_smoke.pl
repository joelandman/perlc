# D346: tr/// must expand \xHH (and \xH) escapes in its search/replace
# lists.  Only \n \t \r used to be expanded, so tr/\x0d\x0a// searched for
# the literal characters backslash,x,0,d instead of CR,LF and deleted
# nothing.  The real shape this came from is Mojo::Headers::parse, which
# strips CR/LF from a raw header buffer with a tr over \x0d\x0a.  Here a
# dirty "local\r\nhost" must come out as "localhost" with a count of 2;
# without the expansion the count is 0 and the buffer is untouched.
use strict;
use warnings;

# delete-form tr over \x0d\x0a on clean / dirty / empty strings
sub show {
    my ($label, $s) = @_;
    my $n = ($$s =~ tr/\x0d\x0a//);
    print "$label: n=$n s=[$$s]\n";
}
my $a = "localhost";      show("clean  ", \$a);
my $b = "local\r\nhost";  show("dirty  ", \$b);
my $c = "";               show("empty  ", \$c);

# standard substitution tr (return = count of chars translated)
my $d = "abc"; my $n1 = ($d =~ tr/abc/xyz/);
print "sub abc->xyz: n=$n1 d=[$d]\n";

# delete a single char via \x0a
my $e = "a\nb\nc\n"; my $n2 = ($e =~ tr/\x0a//);
print "del \\x0a x3: n=$n2 e=[$e]\n";