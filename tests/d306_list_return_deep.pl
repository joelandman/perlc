# D306 deep: hash returns through every return path, package-qualified
# list calls, list results spread into list assignments, local, anon
# arrays and hashes; Module::CoreList and Pod::Html::Util's shapes.
use strict; use warnings;
use File::Spec;

sub ret_hash      { my %e = (k1 => 'v1', k2 => 'v2', k3 => 'v3'); return %e; }
sub last_hash     { my %e = (x => 10, y => 20); %e }
sub ret_hashref   { my $r = { p => 1, q => 2 }; return %$r; }
sub ret_empty     { my %e; return %e; }
our %pkg = (g1 => 'a', g2 => 'b');
sub ret_global    { return %pkg; }
sub cond_hash     { my ($w) = @_; my %e = (w => $w); return %e if $w; return (); }

for my $f (\&ret_hash, \&last_hash, \&ret_hashref, \&ret_empty, \&ret_global) {
    my %h = $f->();
    my @l = $f->();
    my $s = $f->();
    print join(",", map { "$_=$h{$_}" } sort keys %h), " list=", scalar(@l), " scalar=", $s, "\n";
}
my %c1 = cond_hash(5);  print join(",", %c1), "\n";
my %c2 = cond_hash(0);  print scalar(keys %c2), "\n";
my @merged = (ret_hash(), last_hash());
print scalar(@merged), "\n";
my %m = (ret_global(), extra => 1);
print join(",", map { "$_=$m{$_}" } sort keys %m), "\n";
print "in-if\n" if ret_hash();
print "count=" . ret_hash() . "\n";

# _undelta (Module::CoreList) shape
sub undelta {
    my ($delta) = @_;
    my (%expanded, $delta_from, $base, $changed, $removed);
    for my $v (sort keys %$delta) {
        ($delta_from, $changed, $removed) = @{$delta->{$v}}{qw(delta_from changed removed)};
        $base = $delta_from ? $expanded{$delta_from} : {};
        my %full = (%$base, %{$changed || {}});
        delete @full{ keys %$removed };
        $expanded{$v} = \%full;
    }
    return %expanded;
}
my %delta = (5 => { changed => { a => 1, b => 2 }, removed => {} },
             5.001 => { delta_from => 5, changed => { c => 3 }, removed => { a => 1 } });
my %u = undelta(\%delta);
print join(";", map { "$_=" . join("/", sort keys %{$u{$_}}) } sort keys %u), "\n";

package CL;
our %version = (5 => { strict => 1 }, 5.001 => { strict => 1 }, 5.002 => { x => 1 });
sub first_release_raw { my $m = shift; return grep { exists $version{$_}{$m} } keys %version; }
sub removed_raw {
    my $mod = shift;
    return unless my @perls = sort { $a cmp $b } first_release_raw($mod);
    my $last = pop @perls;
    my @removed = grep { $_ > $last } sort { $a cmp $b } keys %version;
    return @removed;
}
sub removed_from { my @perls = &removed_raw; return shift @perls; }
sub names { return (qw(c a b)) }
sub sorted_names { join ",", sort names() }
sub rev_names { join ",", reverse names() }
sub mapped { join ",", map { uc } names() }
sub counted { my @x = names(); scalar(@x) }
package main;
print CL::removed_from('strict') // 'undef', "\n";
print CL::removed_from('x') // 'undef', "\n";
print CL::removed_from('none') // 'undef', "\n";
print CL::sorted_names(), " ", CL::rev_names(), " ", CL::mapped(), " ", CL::counted(), "\n";

# Pod::Html::Util::unixify shape: File::Spec class methods in list assignment
sub unixify {
    my $full_path = shift;
    return '' unless $full_path;
    my ($vol, $dirs, $file) = File::Spec->splitpath($full_path);
    my @dirs = $dirs eq File::Spec->curdir()
               ? (File::Spec::Unix->curdir())
               : File::Spec->splitdir($dirs);
    unshift @dirs, '' if File::Spec->file_name_is_absolute($full_path);
    return $file unless scalar(@dirs);
    return File::Spec::Unix->catfile(File::Spec::Unix->catdir(@dirs), $file);
}
print unixify($_), "\n" for "a/b/c.txt", "/x/y", "./pod2htmd.tmp", "/", "rel";
my @parts = File::Spec->splitdir("/a/b/c");
print scalar(@parts), ":", join("|", @parts), "\n";
my ($v2, $d2) = File::Spec::Unix->splitpath("/q/r", 1);
print "[$v2][$d2]\n";
our @loc; { local @loc = File::Spec->splitdir("p/q"); print "@loc\n"; }
my $aref = [ File::Spec->splitpath("/m/n") ];
print scalar(@$aref), "\n";
my %hh = (File::Spec->splitpath("/m/n"), 'tail');
print join(",", map { defined $_ ? "<$_>" : 'u' } sort keys %hh), "\n";
