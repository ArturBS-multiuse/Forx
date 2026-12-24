import std;
import fs;
import suite_support.fx;

extern func doubleValue(value int) int;

struct Leaf {
    value int;

    func add(amount int) int {
        self.value += amount;
        return self.value;
    }
}

struct Account {
    name string;
    balance int;
    leaf Leaf;

    func credit(amount int) int {
        self.balance += amount;
        return self.leaf.add(amount);
    }
}

var leaf Leaf;
leaf.value = 1;

var account Account;
account.name = "Ada";
account.balance = 100;
account.leaf = leaf;

std.println(account.credit(41));

with account as a {
    a.balance += 1;
    std.println(a.balance);
}

with account.leaf {
    value += 1;
}
std.println(account.leaf.value);

var pointer *Account = &account;
with pointer {
    balance += 1;
}
std.println(account.balance);
trash pointer;

std.println(doubleValue(21));

var output File = fs.open("w", "tests/.forx-suite-file.tmp");
std.println(output.isOpen());
std.println(output.write("Forx-file-ok\n"));
trash output;

var input File = fs.open("r", "tests/.forx-suite-file.tmp");
var contents string = input.read();
std.println(contents == "Forx-file-ok\n");
trash input;
