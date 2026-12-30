# D366 deep: a trailing comma before the enclosing call's ')' after a
# map/grep/reverse block list — the CPAN::Distribution `join(" ", map {...}
# @list, )` shape — plus deref / expr / nested forms and regressions (no
# trailing comma, paren list, sort, statement level, greedy list). A list-less
# `map {B} )` is still a parse error in both perl and perlc (not tested here —
# a parse error isn't expressible as a byte-for-byte stdout diff).
my @x = qw(a b c);
my $r = \@x;

# trailing comma before the enclosing ')' — the D366 fix
print "map=[",   join(",", map {uc $_} @x, ),         "]\n";
print "map2=[",  join(",", map {uc $_} @x,),          "]\n";
print "grep=[",  join(",", grep {$_ ne 'a'} @x, ),    "]\n";
print "rev=[",   join("|", reverse @x, ),             "]\n";
print "expr=[",  join(",", map uc($_), @x, ),         "]\n";
print "deref=[", join(" ", map {uc $_} @{$r}, ),      "]\n";
print "nested=[", join("/", join(",", map {uc $_} @x, ), "z"), "]\n";

# regressions — forms that must keep working exactly as before
print "plain=[",  join(",", map {uc $_} @x),          "]\n";
print "paren=[",  join(",", map {uc $_} (@x, )),      "]\n";
print "sort=[",   join(",", sort { $a cmp $b } @x, ), "]\n";
my @y = map {uc $_} @x, ;
print "stmt=[",   join(",", @y),                      "]\n";
# map's LIST stays greedy: `map {..} @x, "d"` maps over (@x, "d")
print "greedy=[", join(",", map {uc $_} @x, "d"),     "]\n";