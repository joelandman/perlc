use Mojo::Util qw(trim camelize decamelize slugify sha1_sum);

# trim
print "trim<[", trim("\t foo bar \n"), "]\n";

# camelize
print "cam<[", camelize("foo_bar_baz"), "]\n";

# decamelize (class-ish)
print "dec<[", decamelize("FooBar::Baz"), "]\n";

# slugify
print "slug<[", slugify("Joel is a slug!!"), "]\n";

# sha1 (alias) - digest of "foo"
print "sha1<[", sha1_sum("foo"), "]\n";
