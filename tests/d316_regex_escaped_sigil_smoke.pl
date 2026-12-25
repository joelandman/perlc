# D316: in a REGEX pattern, a backslash-escaped \@ or \$ is a LITERAL sigil
# and must NOT interpolate (an unescaped $var / @arr still does). This is
# what Mojo::Loader::load_class relies on: its
#   return 1 if $@ =~ /^Can't locate \Q<class_to_path $class>\E in \@INC/
# check only catches a missing module when \@INC stays the literal text
# "@INC". Double-quoted strings are unaffected (the lexer's D51 \x02 marker
# already handles those).
use strict; use warnings;
my $foo = "BARVAL";
my @arr = ("a","b");

my $s1 = 'text $foo and @arr here';
print "esc-dollar literal = ", ($s1 =~ m/\$foo/ ? 1 : 0), "\n";   # 1
print "esc-at literal     = ", ($s1 =~ m/\@arr/ ? 1 : 0), "\n";   # 1

my $s2 = 'BARVAL and a b';
print "unesc-dollar value = ", ($s2 =~ m/$foo/  ? 1 : 0), "\n";   # 1
print "unesc-at value     = ", ($s2 =~ m/@arr/  ? 1 : 0), "\n";   # 1
print "esc-dollar nomatch = ", ($s2 =~ m/\$foo/ ? 1 : 0), "\n";   # 0

# the Loader.pm shape, against a literal "@INC"
my $at = 'Can\'t locate Foo.pm in @INC at line 0.';
my $p  = 'Foo.pm';
print "loader-regex       = ", ($at =~ m/^Can't locate \Q$p\E in \@INC/ ? 1 : 0), "\n";  # 1