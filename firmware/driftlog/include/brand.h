// The name of the module, in one place: its screen, its web pages and the phone app all take it from here.
// BRAND_REST is the short name, for a browser tab and under the icon on a phone. How the name and the logo
// are drawn: logo.h.
//
// These are #defines and not constants, because the compiler glues texts that stand next to each other
// together: "Hello " BRAND_REST. That also works in the middle of a web page.
#pragma once
#define BRAND_FIRST "The Old"
#define BRAND_REST "Voltage Shack"
#define BRAND_NAME BRAND_FIRST " " BRAND_REST
