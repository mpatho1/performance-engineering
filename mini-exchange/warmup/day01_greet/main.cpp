#include "greet.h"
using namespace std;

int main(int argc, char* argv[]){
    greet(argc > 1 ? argv[1] : "erdalkolay6");
}