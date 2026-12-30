# D366 smoke: a trailing comma before the enclosing call's closing ')' after
# a map/grep/reverse block list — the shape of CPAN::Distribution's
# `join(" ", map {Cls->m($_)} @list, )` (line 2664), which was a hard parse
# error ("unexpected token ')'").
my @x = qw(a b);
print "map=[",  join(",", map {uc $_} @x, ),      "]\n";
print "grep=[", join(",", grep {$_ ne 'a'} @x, ), "]\n";
print "rev=[",  join("|", reverse @x, ),          "]\n";