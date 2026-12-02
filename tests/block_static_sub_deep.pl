# Block-scoped lexicals shared with named subs (D296): scalars, arrays and
# hashes; several subs sharing one variable; a block lexical shadowing a
# file-scope one; nested blocks; the static used before and after the
# block's own code runs; and a user sub named like a native builtin
# (which/where) that must win over File::Which.
use strict;
use warnings;

{
    my @stack;
    sub push_it { push @stack, @_; scalar @stack }
    sub pop_it  { pop @stack }
    sub peek_all { join ",", @stack }
}
push_it(1, 2); push_it(3);
print "stack: ", peek_all(), " popped ", pop_it(), " left ", peek_all(), "\n";

{
    my $greeting = "hello";
    sub greet { "$greeting, $_[0]" }
    sub set_greeting { $greeting = shift }
}
print greet("a"), "\n";
set_greeting("hi");
print greet("b"), "\n";

my $level = "file";
{
    my $level = "block";
    sub level_seen { $level }
}
print "shadow: sub sees ", level_seen(), ", main sees $level\n";

{
    my $outer = "o";
    {
        my $inner = "i";
        sub both { "$outer$inner" }
    }
}
print "nested: ", both(), "\n";

{
    my %seen = (init => 1);
    sub seen_count { my $k = shift; $seen{$k}++; scalar keys %seen }
}
print "hash static: ", seen_count("x"), " ", seen_count("x"), " ", seen_count("y"), "\n";

{ sub which { "my which($_[0])" } sub where { "my where" } }
print which("ls"), " / ", where("ls"), "\n";
