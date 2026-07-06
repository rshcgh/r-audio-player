#include "RipCore.h"

#include <stdio.h>
#include <string.h>

int main(int argc, const char** argv)
{
    RapCdRipRequest request;
    RapCdRipPlan plan;
    char error[1024];
    int parsed = rap_cd_parse_args(argc, argv, &request, &plan);

    if (parsed == 2)
    {
        puts(plan.message);
        return 0;
    }

    if (parsed == 0)
    {
        fputs(plan.message[0] ? plan.message : "invalid cd rip arguments", stderr);
        fputc('\n', stderr);
        return 1;
    }

    if (rap_cd_rip_disc(&request, NULL, NULL, error, sizeof(error)))
    {
        puts("cd rip complete");
        return 0;
    }

    fputs(error[0] ? error : "cd rip failed", stderr);
    fputc('\n', stderr);
    return 1;
}
