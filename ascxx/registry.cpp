#include "registry.h"

extern "C"{
#include <ascend/compiler/importhandler.h>
}

#include <stdexcept>

/*void
Registry::setInteger(const char *key, intptr_t val){
	importhandler_setsharedpointer(key,(void *)val);
}*/

void
Registry::setPointer(const char *key, void *val){
	importhandler_setsharedpointer(key,val);
}

Instanc *
Registry::getInstance(const char *key){
	struct Instance *instance = (struct Instance *)importhandler_getsharedpointer(key);
	if(!instance)throw std::runtime_error("No active instance in the registry");
	return new Instanc(instance);
}

Simulation &
Registry::getSimulation(const char *key){
	// how dangerous is this!
	Simulation *s = (Simulation *)importhandler_getsharedpointer(key);
	if(s==NULL){
		throw std::runtime_error("Simulation pointer was NULL");
	}
	CONSOLE_DEBUG("Simulation 'sim' = %p",s);
	return (Simulation &)(*s);
}

#ifdef ASCXX_USE_PYTHON

void
Registry::setPyObject(const char *key, PyObject *val){
	importhandler_setsharedpointer(key,(void *)val);
}

#endif
