package ChildBegin;
BEGIN { *FLAG = \&ParentBegin::FLAG unless defined &FLAG }
sub show { (FLAG and "T") || "F" }
1;
