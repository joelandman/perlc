package ParentBegin;
BEGIN { *FLAG = sub () { 0 } unless defined &FLAG }
use ChildBegin;
1;
