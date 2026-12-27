//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#include "messages.h"
#include <cstring>

namespace Messages {

Buffered_Message read(Simple_Fifo &fifo) noexcept
{
    Buffered_Message msg;
    msg.header = (Message_Header *)fifo.read(sizeof(Message_Header), msg.offset);
    if (!msg.header || !fifo.read_padding(msg.offset))
        return Buffered_Message{};
    msg.data = (uint8_t *)fifo.read(msg.header->size, msg.offset);
    if (!msg.data || !fifo.read_padding(msg.offset))
        return Buffered_Message{};
    return msg;
}

void finish_read(Simple_Fifo &fifo, const Buffered_Message &msg) noexcept
{
    fifo.finish_read(msg.offset);
}

template <class M>
static bool read_message(M &msg, const void *data, unsigned size) noexcept
{
    if (size != sizeof(M))
        return false;
    std::memcpy((void *)&msg, data, sizeof(M));
    return true;
}

static bool check_program(const Bank_Id &bank, unsigned program = 0) noexcept
{
    return bank.percussive <= 1 && bank.msb < 128 && bank.lsb < 128 && program < 128;
}

bool check_user_message(User_Message tag, const void *data, unsigned size) noexcept
{
    const unsigned empty_size = sizeof(User::RequestBankSlots);

    switch (tag) {
    case User_Message::Midi:
        return size >= 1 && size <= 3;
    case User_Message::Panic:
    case User_Message::RequestBankSlots:
    case User_Message::RequestFullBankState:
    case User_Message::RequestChipSettings:
    case User_Message::RequestActivePart:
    case User_Message::RequestBankTitle:
#if defined(ADLPLUG_OPL3)
    case User_Message::SelectOptimal4Ops:
#endif
        return size == empty_size;
    case User_Message::RequestSelections:
        return size == sizeof(User::RequestSelections);
    case User_Message::ClearBanks:
        return size == sizeof(User::ClearBanks);
    case User_Message::LoadGlobalParameters:
        return size == sizeof(User::LoadGlobalParameters);
    case User_Message::SetBankTitle:
        return size == sizeof(User::SetBankTitle);
    case User_Message::LoadInstrument: {
        User::LoadInstrument msg;
        return read_message(msg, data, size) && msg.part < 16 && check_program(msg.bank, msg.program);
    }
    case User_Message::EditPart: {
        User::EditPart msg;
        return read_message(msg, data, size) && msg.part < 16 && check_program(msg.bank, msg.program);
    }
    case User_Message::CreateInstrument: {
        User::CreateInstrument msg;
        return read_message(msg, data, size) && check_program(msg.bank, msg.program);
    }
    case User_Message::DeleteInstrument: {
        User::DeleteInstrument msg;
        return read_message(msg, data, size) && check_program(msg.bank, msg.program);
    }
    case User_Message::DeleteBank: {
        User::DeleteBank msg;
        return read_message(msg, data, size) && check_program(msg.bank);
    }
    case User_Message::RenameBank: {
        User::RenameBank msg;
        return read_message(msg, data, size) && check_program(msg.bank);
    }
    case User_Message::RenameProgram: {
        User::RenameProgram msg;
        return read_message(msg, data, size) && check_program(msg.bank, msg.program);
    }
    case User_Message::SelectProgram: {
        User::SelectProgram msg;
        return read_message(msg, data, size) && msg.part < 16 && check_program(msg.bank, msg.program);
    }
    case User_Message::SetActivePart: {
        User::SetActivePart msg;
        return read_message(msg, data, size) && msg.part < 16;
    }
    }
    return false;
}

Buffered_Message write(Simple_Fifo &fifo, const Message_Header &hdr) noexcept
{
    Buffered_Message msg;
    msg.header = (Message_Header *)fifo.write(sizeof(Message_Header), msg.offset);
    if (!msg.header || !fifo.write_padding(msg.offset))
        return Buffered_Message{};
    *msg.header = hdr;
    msg.data = fifo.write(msg.header->size, msg.offset);
    if (!msg.data || !fifo.write_padding(msg.offset))
        return Buffered_Message{};
    return msg;
}

void finish_write(Simple_Fifo &fifo, Buffered_Message &msg) noexcept
{
    fifo.finish_write(msg.offset);
}

}  // namespace Messages
