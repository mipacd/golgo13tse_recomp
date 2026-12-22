// Keep the same four-byte state format for distinct integral spellings.
template<typename DataType>
void restore(DataType &data) {
    static_assert(std::is_integral<DataType>::value && sizeof(DataType)==4, "unsupported state field");
    uint32_t value=0;
    restore(value);
    data=static_cast<DataType>(value);
}
