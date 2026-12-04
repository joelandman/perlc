# D299b: UTF-8 flag and hash keys, every key path, vs perl.
use utf8;
use Encode;
use Storable qw(dclone);
binmode STDOUT, ':utf8';
sub flag { Encode::is_utf8($_[0]) ? "u" : "b" }
my $e  = decode_utf8("\xc3\xa9");          # é, flagged
my $eb = "\x{e9}";                          # é, bytes
my $w  = decode_utf8("\xe2\x98\xba");      # ☺, flagged
my $wr = Encode::encode_utf8($w);           # its raw bytes

# store / fetch / exists / delete across forms
my %h;
$h{$e} = "e";
print "1: ", join(",", map { $h{$_} // "u" } $e, $eb, "é", "\x{e9}"), "\n";
print "1: ", (exists $h{$eb} ? 1 : 0), (exists $h{"é"} ? 1 : 0), " ", (delete $h{$eb}), " ", scalar(keys %h), "\n";
$h{$w} = "w"; $h{$wr} = "raw";
print "1: ", scalar(keys %h), " $h{$w} $h{$wr} $h{'☺'}\n";
print "1: ", (delete $h{$wr}), " ", (exists $h{$w} ? 1 : 0), " ", scalar(keys %h), "\n";

# the key's flag follows its latest store, as perl's
my %f;
$f{$e} = 1;  my ($k1) = keys %f;
$f{$eb} = 2; my ($k2) = keys %f;
$f{$e} = 3;  my ($k3) = keys %f;
print "2: ", flag($k1), flag($k2), flag($k3), " ", length($k1), " $f{$eb}\n";
my %g = ($w => 1, x => 2, $e => 3);
print "2: ", join(",", map { length($_) . flag($_) } sort keys %g), "\n";

# list assignment, copies, slices, each, map
my %l = ($e => "a", $eb => "b", "x" => "c");
print "3: ", scalar(keys %l), " $l{$e}\n";
my %c = %l; print "3: ", scalar(keys %c), " ", $c{"é"}, "\n";
my @s = @l{$e, $eb, "x"}; print "3: @s\n";
@l{$w, $wr} = ("W", "R"); print "3: ", scalar(keys %l), " $l{$w}$l{$wr}\n";
my $n = 0; while (my ($k, $v) = each %l) { $n++ if exists $l{$k} } print "3: each $n\n";
my %m = map { $_ => 1 } ($e, $eb, $w, $wr); print "3: ", scalar(keys %m), "\n";
my $r = \%l; print "3: ", $r->{$eb}, " ", (exists $r->{"é"} ? 1 : 0), "\n";

# nested autovivification and counting
my %nest; $nest{$e}{x} = 1; $nest{$eb}{y} = 2; push @{ $nest{$w} }, 3;
print "4: ", scalar(keys %nest), " ", join(",", sort keys %{ $nest{"é"} }), " ", scalar(@{ $nest{"☺"} }), "\n";
my %cnt; $cnt{$_}++ for ($e, $eb, "é", $w, $wr); print "4: ", join(",", map { $cnt{$_} } sort keys %cnt), "\n";

# use utf8 literal and bareword keys
my %lit = (é => 1, "☺" => 2, café => 3);
print "5: $lit{$e} $lit{$w} ", $lit{decode_utf8("caf\xc3\xa9")}, " ", $lit{"caf\x{e9}"}, "\n";
print "5: ", length("\x{e9}"), flag("\x{e9}"), " ", length("é"), flag("é"), " ", ("\x{e9}" eq "é" ? "eq" : "ne"), "\n";

# deep copies keep wide keys
my $dc = dclone({ $w => 1, $e => 2 });
print "6: ", scalar(keys %$dc), " ", $dc->{"☺"}, $dc->{$eb}, " ", (exists $dc->{$wr} ? 1 : 0), "\n";
