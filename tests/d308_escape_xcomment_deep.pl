# D308 deep: every punctuation escape, the escapes that stop a subscript,
# arrow or package after a variable, qq delimiters, heredocs, and /x
# comments in m//, s///, qr// and split with character classes and \#.
use strict; use warnings;
my $all = "\!\"\#\%\&\'\(\)\*\+\,\.\/\;\<\=\>\?\]\^\`\|\}\~";
print "$all\n";
print length($all), "\n";
my %h = (x => 'H'); my @a = ('A'); my $x = "X"; my $r = [1];
print "$x\{x} $x\[0] $x\->[0] $x\::y $h{x} $a[0] $r->[0]\n";
print "\{\[\-\:\n";
print qq{brace \} and \{}, "\n";
print qq(paren \) and \(), "\n";
print qq[bracket \] and \[], "\n";
print <<"EOT";
here \(doc\) \$x \@a $x\{
EOT
print "\\\(bu \\\\ \\\$x\n";
my $u;
my $s = "a#b c";
print "1\n" if $s =~ m/ a \# b   # $u comment
                       \s c /x;
print "2\n" if $s =~ m/ a [#] b # $u comment
                       /x;
my $v = "c";
print "3\n" if $s =~ m/ \s $v   # trailing $u and @x
                      /x;
(my $t = "aXbXc") =~ s/ X   # $u here too
                      /-/gx;
print "$t\n";
my $q = qr/ b   # $u
            /x;
print "4\n" if "abc" =~ $q;
my @f = split / , \s*  # $u
               /x, "p, q,r";
print join("|", @f), "\n";
print "5\n" if "a#" =~ /a#/;   # no /x: # is literal
# a ${ } / @{ } block is code: its escapes are not string escapes
print "calc: ${\(3 + 4)} list: @{[ join '\(', 'a', 'b' ]} ref: ${\ 'x'}\n";
print qq{q: ${\(1 + 1)} \(\)\n};
