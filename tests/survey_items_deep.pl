# D299c: survey-only items in depth, vs perl.
use Getopt::Long;
use Encode;
# delete: reference slices and key/value slices
my $hr = { x => 1, y => 2, z => 3 };
my @e = delete @{$hr}{qw(x)}; my @f = delete @$hr{"y", "q"};
print "1: @e ", join(",", map { $_ // "u" } @f), " ", scalar(keys %$hr), "\n";
my %o = (a => 1, b => 2, c => 3); my %kv = delete %o{qw(a b)};
print "1: ", join(",", map {"$_=$kv{$_}"} sort keys %kv), " ", scalar(keys %o), "\n";
my @arr = (10, 20, 30, 40); my %ia = delete %arr[1, 3];
print "1: ", join(",", map {"$_=$ia{$_}"} sort keys %ia), " ", join(",", map { $_ // "u" } @arr), "\n";
my $ar = [1, 2, 3]; my @g = delete @{$ar}[0, 2]; my $last = delete @$hr{"z"};
print "1: @g ", scalar(@$ar), " $last\n";
# opendir / closedir handles stay defined
my $ok = opendir(my $dh, "/no/such/dir");
print "2: ", ($ok ? 1 : 0), (defined $dh ? 1 : 0), (defined(readdir($dh)) ? 1 : 0), "\n";
opendir(my $d2, "/") or die; my $c = closedir($d2) ? 1 : 0;
print "2: $c", (defined $d2 ? 1 : 0), (closedir($d2) ? 1 : 0), "\n";
# Getopt::Long::Configure
sub run {
    my ($cfg, @args) = @_;
    Getopt::Long::Configure("default");
    Getopt::Long::Configure(@$cfg) if @$cfg;
    local @ARGV = @args;
    my ($a, $b, $c, $v, @l) = (0, 0, undef, 0);
    my $ok = GetOptions("a|alpha" => \$a, "b" => \$b, "c=s" => \$c, "v+" => \$v, "list=s" => \@l);
    print join(" ", "3: cfg=@$cfg", "ok=" . ($ok ? 1 : 0), "a=$a", "b=$b", "c=" . ($c // "u"), "v=$v", "l=@l", "rest=@ARGV"), "\n";
}
run([], "-a", "-b", "-c", "x", "file");
run(["bundling"], "-ab", "-cfoo", "-vvv", "file");
run(["bundling"], "-abc", "bar", "--alpha", "rest");
run(["no_ignore_case"], "-A", "-a");
run([], "-A", "--ALPHA", "--alp");
run(["pass_through"], "-a", "--unknown", "-z", "keep");
run(["gnu_getopt"], "-ab", "--list=1", "--list", "2", "--", "-a");
run(["bundling", "no_ignore_case"], "-vv", "-cX");
run(["require_order"], "x", "-a");
run(["permute"], "x", "-a", "y");
# Encode aliases and their conversions
for my $n (qw(us_ascii ISO646-US 646 utf_8 UTF_8 Latin-1 ISO_8859-1 iso_8859_1 UTF16-LE UCS-2 UCS-2LE UCS-4 UTF-7)) {
    my $e = find_encoding($n); print "4: $n=", ($e ? $e->name : "undef"), "\n";
}
my $s = "caf\x{e9}";
for my $n ("Latin-1", "utf_8", "UCS-2BE", "UTF16-LE", "UCS-4", "UTF-7", "646", "UTF-16") {
    my $b = Encode::encode($n, $s);
    my $d = Encode::decode($n, $b);
    printf "5: %s %s %s\n", $n, join(",", map { sprintf "%02x", ord } split //, $b), ($d eq $s ? "rt" : "no-rt");
}
