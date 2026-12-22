#include <limen/utils/serialize/serializable.h>

 void limen::Serializable::deserialize( const Serializer& input ) {
 	this->deserialize((const Serializer::input_t&) input);
 }

void limen::Serializable::operator<<( const Serializer::input_t& input ) {
	this->deserialize(input);
}
void limen::Serializable::operator>>( Serializer::output_t& output ) {
	output = this->serialize();
}