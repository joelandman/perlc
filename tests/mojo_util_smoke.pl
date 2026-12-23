use Mojo::Util qw(trim camelize decamelize slugify sha1_sum punycode_encode punycode_decode);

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

# ---- punycode ----
# encode is always ASCII output (punycode), safe to print directly
print "pe<[", punycode_encode("hello"), "]\n";
# decode producing Latin-1-only output (all code points <= 255)
print "pd<[", punycode_decode("bcher-kva"), "]\n";
