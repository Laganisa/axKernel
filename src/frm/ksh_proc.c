#include "frm/ksh.h"
#include "ksh_internal.h"
#include "manage/_mm.h"
#include "manage/_wm.h"
#include "global/_meta.h"

uint8_t proc_split(char **args)
{
    /*
        kshputs_error("sorry yet devo\n");
        return 0;
    */

    uint8_t ret = COMM_OK;
    uint64_t hash_check = fnv1a_hash_64(args[0]);
    uint64_t targs[6] = {0};

    for (int i = 0; i < 6; i++)
    {
        if (args[i] != NULL)
        {
            targs[i] = str_to_uint(args[i]);
        }
    }

    // 누적 OR 으로 나중에 인자 개수 판별
    uint8_t prefix_targs[6] = {0};

    for (int i = 5; i >= 0; i--)
    {
        prefix_targs[i] = targs[i] | (i < 5 ? prefix_targs[i + 1] : 0);
    }

    fcb_t *now_fcb = NULL;
    pcb_t *now_pcb = NULL;

    switch (hash_check)
    {
    // 프로세스 생성 및 실행
    case 0xF5A2F5190CAEA09C:

        // 엔트리 인자를 주는 것이 맞나?
        if (prefix_targs[3] != 0)
        {
            kshputs_error("Syntax : proc crt {entry}\n");
            ret = ARGS_ERR;
            break;
        }

        now_fcb = fm_find(fm_record, args[1]);

        if (now_fcb == NULL)
        {
            kshputs_error("file not found\n");
            ret = COMM_ERR;
            break;
        }

        // todo 파일의 실행 권한을 확인한다음 실행하기
        if (now_fcb->auth == 1)
        {
            kshputs_error("Syntax : proc crt {file name}\n");
            ret = ARGS_ERR;
            break;
        }

        // 프로세스 생성 시 인자를 전달 해야한다면 else 경로
        if (1)
        {
            // todo 임시로 모드값 2를 줌
            now_pcb = proc_turn(fm_record, args[1], NULL, 0, NULL, 2);
        }
        else
        {
            now_pcb = proc_turn(fm_record, args[1], NULL, 0, NULL, 2);
        }

        // NULL이 아니라면 실행
        if (now_pcb == NULL)
        {
            kshputs_error("process creation failed\n");
            ret = UNKNOW_ERR;
            break;
        }
        else
        {
            pm_awake(pm_object, 0, now_pcb);
        }

        ret = COMM_OK;
        log("proc crt done");
        break;

    // 프로세스 삭제
    case 0xCA9A2418F461F5CA:
        if (prefix_targs[3] != 0)
        {
            kshputs_error("Syntax : proc del {entry}\n");
            ret = ARGS_ERR;
            break;
        }

        now_fcb = fm_find(fm_record, args[1]);

        if (now_fcb == NULL)
        {
            kshputs_error("file not found\n");
            ret = COMM_ERR;
            break;
        }

        // todo 파일의 권한을 확인
        if (now_fcb->auth == 1)
        {
            kshputs_error("Syntax : proc crt {entry} {proc name}\n");
            ret = ARGS_ERR;
            break;
        }

        // todo 프로세스 삭제 로직
        now_pcb = pm_delete(pm_object, now_fcb->fid, 0);

        if (now_pcb == NULL)
        {
            kshputs_error("process not found or cannot be deleted\n");
            ret = COMM_ERR;
            break;
        }

        ret = COMM_OK;
        break;

    // 프로세스 정보
    case 0xF5D6A8C57AB94F05:
        if (prefix_targs[4] != 0)
        {
            kshputs_error("Syntax : proc info {entry} {(page level)}\n");
            ret = ARGS_ERR;
            break;
        }

        now_fcb = fm_find(fm_record, args[1]);

        if (now_fcb == NULL)
        {
            kshputs_error("file not found\n");
            ret = COMM_ERR;
            break;
        }

        // todo: 보기 권한이 있는지 확인
        if (now_fcb->auth == 1)
        {
            kshputs_error("Syntax : proc crt {entry} {proc name}\n");
            ret = ARGS_ERR;
            break;
        }

        for (int i = 0; i < MAX_PCB_SIZE; i++)
        {
            pcb_t *pcb = &pm_object->PMv1_mem[i];

            if (pcb->fid == now_fcb->fid)
            {
                now_pcb = pcb;
                break;
            }
        }

        if (now_pcb == NULL)
        {
            kshputs_error("process not found\n");
            ret = COMM_ERR;
            break;
        }

        wputs("proc id : ");
        fput_uint(now_pcb->id);
        wputs("  proc pid : ");
        fput_uint(now_pcb->p_id);
        wputs("  proc state : ");

        // 스케쥴링 정책이 완료되면

        if (now_pcb->state)
        {
        }
        else if (now_pcb->state)
        {
        }

        wputs("\nproc control : ");

        for (int i = 0; i < MAX_CONTROL_NUM; i++)
        {
            ctrl_t now_ctrl = now_pcb->control[i];

            if (now_ctrl.is_ctrl_alloc)
            {

                if (now_ctrl.is_file)
                {
                    fcb_t *new_fcb = now_ctrl.use_file;
                    wputs((const char *)new_fcb->alias);
                }
                else
                {
                    dcb_t *now_dcb = now_ctrl.use_dev;
                    wputs((const char *)now_dcb->name);
                }
                wputs("\n");
            }
            else
            {
                wputs("not control alloc\n");
            }
        }

        wputs("\nproc page L0 :\n");
        if (now_pcb->page_i == NULL)
        {
            wputs("page table not allocated\n");
        }
        else
        {
            uint16_t allocated_entries = 0;
            for (uint16_t i = 0; i < 512; i++)
            {
                page_t *next_level = now_pcb->page_i->pages[i];
                if (next_level != NULL)
                {
                    allocated_entries++;
                    wputs("L0[");
                    fput_uint(i);
                    wputs("] table: ");
                    whex((uint64_t)next_level);
                    wputs("\n");
                }
            }
            if (allocated_entries == 0)
            {
                wputs("no allocated L0 entries\n");
            }
        }

        break;

        // 프로세스 상태(생명주기) 변경
    case 0xF5FAF8190CF91B8B:
        if (prefix_targs[3] != 0)
        {
            kshputs_error("Syntax : proc chg {mod}\n");
            ret = ARGS_ERR;
            break;
        }

        // todo  권한이 있는지 확인 실행 권한이 있어야 함
        now_fcb = fm_find(fm_record, args[2]);

        if (now_fcb == NULL)
        {
            kshputs_error("file not found\n");
            ret = COMM_ERR;
            break;
        }

        if (now_fcb->auth == 1)
        {
            kshputs_error("Syntax : proc crt {entry} {proc name}\n");
            ret = ARGS_ERR;
            break;
        }

        // todo 큐에서 위치 변경

        break;

    // 모든 프로세스 목록 보기
    case 0xBF779AAD69748141:
        if (prefix_targs[2] != 0)
        {
            kshputs_error("Syntax : proc list\n");
            ret = ARGS_ERR;
            break;
        }

        // 프로세스 큐에서 있는 프로세스들을 보여주기

        pm_object->PMv1_mem[0];

        break;

        // 도움
    case 0x0A9918CC5FA26ABA:
        if (targs[3] != 0)
        {
            kshputs_error("Syntax : proc help\n");
            ret = ARGS_ERR;
            break;
        }

        break;

    default:
        kshputs_error("Syntax : proc {command} {args}\n");
        ret = COMM_ERR;
        break;
    }

    return ret;
}
