#include <iostream>
#include "greet.h"
using namespace std;

void greet(std::string_view name){
    cout << "Hello, " << name << "!\n" << endl;
}