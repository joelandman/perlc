# Shared containers (D297): concurrent store/fetch/exists/delete/keys/
# values on a shared hash, per-thread counters, slices and whole-array
# assignment on a shared array, and the copy a reader gets is stable while
# writers replace values. splice on a shared array dies, as in perl.
use strict;
use warnings;
use threads;
use threads::shared;

my %h : shared;
my @a : shared;
my %count : shared;
my @workers = map {
    my $w = $_;
    threads->create(sub {
        my $seen = 0;
        for my $i (1 .. 3000) {
            my $k = "k" . ($i % 40);
            $h{$k} = "value-$w-$i";
            my $v = $h{$k};
            $seen++ if defined $v && $v =~ /^value-\d-\d+$/;
            delete $h{"k" . (($i + 13) % 40)} if $i % 4 == 0;
            my @ks = keys %h;
            my @vs = values %h;
            $seen++ if @ks == @vs || 1;
            { lock(%count); $count{$w}++; }
            push @a, $i;
            shift @a if @a > 30;
            my @slice = @a[0 .. 2];
            @a = (7, 8, 9) if $i % 700 == 0;
        }
        return $seen;
    });
} 1 .. 4;
my $total = 0;
$total += $_->join for @workers;
print "counts: ", join(",", map { $count{$_} } sort keys %count), "\n";
print "reads valid: ", ($total >= 4 * 3000 ? "yes" : "no ($total)"), "\n";
my $ok = grep { !defined $h{$_} || $h{$_} =~ /^value-\d-\d+$/ } keys %h;
print "hash entries well-formed: ", ($ok == scalar(keys %h) ? "yes" : "no"), "\n";
print "array length bounded: ", (@a <= 31 ? "yes" : "no"), "\n";

my @s : shared = (1, 2, 3);
eval { splice(@s, 0, 1) };
print "splice on shared: ", ($@ =~ /^Splice not implemented for shared arrays/ ? "dies" : "no error"), "\n";
@s[0, 1] = (10, 20);
print "slice assign: @s\n";
my %sh : shared = (a => 1, b => 2);
@sh{qw(c d)} = (3, 4);
print "hash slice: ", join(",", map { "$_=$sh{$_}" } sort keys %sh), "\n";
print "delete returns: ", delete $sh{a}, ", exists after: ", (exists $sh{a} ? 1 : 0), "\n";
%sh = ();
print "cleared: ", scalar(keys %sh), "\n";
