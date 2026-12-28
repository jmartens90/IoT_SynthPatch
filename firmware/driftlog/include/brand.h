// The name of the module, in one place: its screen, its web pages and the phone app all take it from here.
// Two parts, because the name is written in two styles: The Old in bold, the rest in red italics.
//
// These are #defines and not constants, because the compiler glues texts that stand next to each other
// together: "Hello " BRAND_REST. That also works in the middle of a web page.
#pragma once
#define BRAND_FIRST "The Old"
#define BRAND_REST "Voltage Shack"
#define BRAND_NAME BRAND_FIRST " " BRAND_REST
