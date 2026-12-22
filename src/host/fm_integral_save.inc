// Additional 32-bit integral spellings used by Newlib and 32-bit hosts.
// Included inside the synthesizer's state serializer, after its exact overloads.
template<typename DataType>
void save(DataType &data) {
    static_assert(std::is_integral<DataType>::value && sizeof(DataType)==4, "unsupported state field");
    uint32_t value=static_cast<uint32_t>(data);
    save(value);
}
