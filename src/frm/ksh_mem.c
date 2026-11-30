#include "frm/ksh.h"
#include "ksh_internal.h"
#include "manage/_wm.h"

static uint8_t mem_parse_address(const char *text, uint64_t *address)
{
    if (text == NULL || address == NULL || *text == '\0')
    {
        return FALSE;
    }

    uint8_t base = 10;
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
    {
        base = 16;
        text += 2;
        if (*text == '\0')
        {
            return FALSE;
        }
    }

    uint64_t value = 0;
    for (; *text != '\0'; text++)
    {
        uint8_t digit;
        if (*text >= '0' && *text <= '9')
        {
            digit = (uint8_t)(*text - '0');
        }
        else if (base == 16 && *text >= 'a' && *text <= 'f')
        {
            digit = (uint8_t)(*text - 'a' + 10);
        }
        else if (base == 16 && *text >= 'A' && *text <= 'F')
        {
            digit = (uint8_t)(*text - 'A' + 10);
        }
        else
        {
            return FALSE;
        }

        if (digit >= base || value > (~0ULL - digit) / base)
        {
            return FALSE;
        }
        value = value * base + digit;
    }

    *address = value;
    return TRUE;
}

static uint8_t mem_dump_address(uint64_t address)
{
    const uint64_t dump_size = 16;
    const uint64_t readable_end = USER_PROC_START + USER_PROC_SIZE;

    if (address < KERNEL_TEXT_START ||
        address > readable_end - dump_size)
    {
        kshputs_error("address is outside readable memory\n");
        return FALSE;
    }

    volatile const uint8_t *memory =
        (volatile const uint8_t *)(uintptr_t)address;

    whex(address);
    wputs(" : ");
    for (uint64_t i = 0; i < dump_size; i++)
    {
        const char *hex = "0123456789ABCDEF";
        char byte[4] = {
            hex[(memory[i] >> 4) & 0xF],
            hex[memory[i] & 0xF],
            ' ',
            '\0'};
        wputs(byte);
    }
    wputs("\n");
    return TRUE;
}

uint8_t mem_split(char **args)
{
    uint8_t ret = COMM_OK;
    uint64_t hash_check = fnv1a_hash_64(args[0]);
    uint64_t targs[6] = {0};

    for (int i = 0; i < 6; i++)
    {
        targs[i] = str_to_uint(args[i]);
    }

    switch (hash_check)
    {

    // 힙 정보
    case 0x0A8F06CC5F99F79F:

        if (targs[3] != 0)
        {
            kshputs_error("Syntax : mem heap\n");
            ret = ARGS_ERR;
            break;
        }
        break;
    // 스택 정보
    case 0x826E7C195D0D550B:
        if (targs[3] != 0)
        {
            kshputs_error("Syntax : mem stk\n");
            ret = ARGS_ERR;
            break;
        }
        break;

    // 전체 정보
    case 0xE6F09B190519DAA4:
        if (targs[3] != 0)
        {
            kshputs_error("Syntax : mem all\n");
            ret = ARGS_ERR;
            break;
        }
        break;

    // 메모리 위치 정보
    case 0xC9E2A983D2171292:
        if (targs[3] != 0)
        {
            kshputs_error("Syntax : mem addr {address}\n");
            ret = ARGS_ERR;
            break;
        }
        {
            uint64_t address;
            if (!mem_parse_address(args[1], &address))
            {
                kshputs_error("invalid address\n");
                ret = ARGS_ERR;
                break;
            }
            if (!mem_dump_address(address))
            {
                ret = COMM_ERR;
            }
        }
        break;

    // 도움
    case 0x0A9918CC5FA26ABA:
        if (targs[3] != 0)
        {
            kshputs_error("Syntax : mem help\n");
            ret = ARGS_ERR;
            break;
        }

        break;

    default:
        kshputs_error("Syntax : mem {command} {args}\n");
        ret = COMM_ERR;
        break;
    }

    return ret;
}
